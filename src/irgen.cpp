// irgen.cpp - AST to IR lowering.
//
// Every local variable gets a numbered slot accessed with Load/Store. This
// keeps lowering simple; mem2reg later promotes the slots to SSA values.
// && || and ?: are lowered to control flow through a hidden variable, which
// mem2reg turns into a Phi.
#include "irgen.h"

#include <map>

#include "parser.h"

namespace minicc {

namespace {

struct LoopTargets {
  int breakTo, continueTo;
};

class FunctionLowering {
 public:
  FunctionLowering(const FunctionDecl& ast, const std::map<std::string, int>& arity)
      : ast_(ast), arity_(arity) {}

  Function run() {
    fn_.name = ast_.name;
    fn_.numParams = static_cast<int>(ast_.params.size());
    cur_ = fn_.newBlock();
    scopes_.emplace_back();
    for (size_t i = 0; i < ast_.params.size(); ++i) {
      if (scopes_.back().count(ast_.params[i]))
        throw CompileError(ast_.line, "duplicate parameter '" + ast_.params[i] + "'");
      int var = declare(ast_.params[i], ast_.line);
      Inst p;
      p.op = Op::Param;
      p.imm = static_cast<int64_t>(i);
      int v = emitValue(p);
      store(var, v);
    }
    lowerStmt(*ast_.body);
    // Falling off the end returns 0 (as main does in C).
    if (!terminated()) {
      Inst r;
      r.op = Op::Ret;
      r.args.push_back(constant(0));
      emit(r);
    }
    for (Block& b : fn_.blocks) {
      if (b.insts.empty() || !isTerminator(b.insts.back().op)) {
        Inst r;  // unreachable block left open after return/break
        r.op = Op::Ret;
        r.args.push_back(constantIn(b.id, 0));
        b.insts.push_back(r);
      }
    }
    rebuildCfg(fn_);
    return fn_;
  }

 private:
  const FunctionDecl& ast_;
  const std::map<std::string, int>& arity_;
  Function fn_;
  int cur_ = 0;
  std::vector<std::map<std::string, int>> scopes_;
  std::vector<LoopTargets> loops_;

  bool terminated() const {
    const auto& insts = fn_.blocks[cur_].insts;
    return !insts.empty() && isTerminator(insts.back().op);
  }

  // After a terminator, code continues in a fresh (unreachable) block.
  void ensureOpen() {
    if (terminated()) cur_ = fn_.newBlock();
  }

  void emit(Inst in) {
    ensureOpen();
    fn_.blocks[cur_].insts.push_back(std::move(in));
  }

  int emitValue(Inst in) {
    in.dst = fn_.newValue();
    int d = in.dst;
    emit(std::move(in));
    return d;
  }

  int constant(int64_t v) {
    Inst c;
    c.op = Op::Const;
    c.imm = v;
    return emitValue(c);
  }

  int constantIn(int block, int64_t v) {
    Inst c;
    c.op = Op::Const;
    c.imm = v;
    c.dst = fn_.newValue();
    fn_.blocks[block].insts.push_back(c);
    return c.dst;
  }

  void jump(int target) {
    Inst b;
    b.op = Op::Br;
    b.t = target;
    emit(b);
  }

  void branch(int cond, int t, int f) {
    Inst b;
    b.op = Op::CondBr;
    b.args.push_back(cond);
    b.t = t;
    b.f = f;
    emit(b);
  }

  int declare(const std::string& name, int line) {
    if (scopes_.back().count(name)) throw CompileError(line, "redeclaration of '" + name + "'");
    int var = fn_.numVars++;
    scopes_.back()[name] = var;
    return var;
  }

  int lookup(const std::string& name, int line) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
      auto f = it->find(name);
      if (f != it->end()) return f->second;
    }
    throw CompileError(line, "undeclared variable '" + name + "'");
  }

  int load(int var) {
    Inst l;
    l.op = Op::Load;
    l.var = var;
    return emitValue(l);
  }

  void store(int var, int value) {
    Inst s;
    s.op = Op::Store;
    s.var = var;
    s.args.push_back(value);
    emit(s);
  }

  static Op binaryOp(const std::string& op) {
    static const std::map<std::string, Op> m = {
        {"+", Op::Add}, {"-", Op::Sub}, {"*", Op::Mul}, {"/", Op::Div}, {"%", Op::Mod}, {"&", Op::And},
        {"|", Op::Or},  {"^", Op::Xor}, {"<<", Op::Shl}, {">>", Op::Shr}, {"==", Op::Eq}, {"!=", Op::Ne},
        {"<", Op::Lt},  {"<=", Op::Le}, {">", Op::Gt},  {">=", Op::Ge}};
    return m.at(op);
  }

  int binary(Op op, int a, int b) {
    Inst in;
    in.op = op;
    in.args = {a, b};
    return emitValue(in);
  }

  // ------------------------------------------------------------ expressions
  int lowerExpr(const Expr& e) {
    switch (e.kind) {
      case ExprKind::Number:
        return constant(e.value);
      case ExprKind::Variable:
        return load(lookup(e.name, e.line));
      case ExprKind::Unary: {
        int a = lowerExpr(*e.args[0]);
        if (e.op == "!") return binary(Op::Eq, a, constant(0));
        Inst in;
        in.op = e.op == "-" ? Op::Neg : Op::Not;
        in.args.push_back(a);
        return emitValue(in);
      }
      case ExprKind::Binary: {
        int a = lowerExpr(*e.args[0]);
        int b = lowerExpr(*e.args[1]);
        return binary(binaryOp(e.op), a, b);
      }
      case ExprKind::LogicalAnd:
      case ExprKind::LogicalOr: {
        bool isAnd = e.kind == ExprKind::LogicalAnd;
        int tmp = fn_.numVars++;
        int rhsBlock = fn_.newBlock(), shortBlock = fn_.newBlock(), join = fn_.newBlock();
        int a = lowerExpr(*e.args[0]);
        if (isAnd) branch(a, rhsBlock, shortBlock);
        else branch(a, shortBlock, rhsBlock);
        cur_ = rhsBlock;
        int b = lowerExpr(*e.args[1]);
        store(tmp, binary(Op::Ne, b, constant(0)));
        jump(join);
        cur_ = shortBlock;
        store(tmp, constant(isAnd ? 0 : 1));
        jump(join);
        cur_ = join;
        return load(tmp);
      }
      case ExprKind::Conditional: {
        int tmp = fn_.numVars++;
        int thenB = fn_.newBlock(), elseB = fn_.newBlock(), join = fn_.newBlock();
        branch(lowerExpr(*e.args[0]), thenB, elseB);
        cur_ = thenB;
        store(tmp, lowerExpr(*e.args[1]));
        jump(join);
        cur_ = elseB;
        store(tmp, lowerExpr(*e.args[2]));
        jump(join);
        cur_ = join;
        return load(tmp);
      }
      case ExprKind::Assign: {
        int var = lookup(e.name, e.line);
        std::string op = e.op;
        bool post = op.size() > 4 && op.compare(op.size() - 4, 4, "post") == 0;
        if (post) op = op.substr(0, op.size() - 4);
        int old = -1;
        if (op != "=") old = load(var);
        int rhs = lowerExpr(*e.args[0]);
        int value = op == "=" ? rhs : binary(binaryOp(op.substr(0, op.size() - 1)), old, rhs);
        store(var, value);
        return post ? old : value;  // x++ yields the old value
      }
      case ExprKind::Call: {
        if (e.name == "print") {
          if (e.args.size() != 1) throw CompileError(e.line, "print takes exactly one argument");
        } else {
          auto it = arity_.find(e.name);
          if (it == arity_.end()) throw CompileError(e.line, "call to undeclared function '" + e.name + "'");
          if (it->second != static_cast<int>(e.args.size()))
            throw CompileError(e.line, "'" + e.name + "' expects " + std::to_string(it->second) + " arguments, got " +
                                           std::to_string(e.args.size()));
        }
        if (e.args.size() > 6) throw CompileError(e.line, "at most 6 arguments are supported");
        Inst c;
        c.op = Op::Call;
        c.callee = e.name;
        for (const auto& a : e.args) c.args.push_back(lowerExpr(*a));
        return emitValue(c);
      }
    }
    return constant(0);
  }

  // ------------------------------------------------------------- statements
  void lowerStmt(const Stmt& s) {
    switch (s.kind) {
      case StmtKind::Empty:
        return;
      case StmtKind::Block: {
        bool newScope = s.name != "<decl-group>";
        if (newScope) scopes_.emplace_back();
        for (const auto& b : s.body) lowerStmt(*b);
        if (newScope) scopes_.pop_back();
        return;
      }
      case StmtKind::VarDecl: {
        int value = s.expr ? lowerExpr(*s.expr) : constant(0);  // uninitialised locals read as 0
        store(declare(s.name, s.line), value);
        return;
      }
      case StmtKind::ExprStmt:
        lowerExpr(*s.expr);
        return;
      case StmtKind::If: {
        int thenB = fn_.newBlock(), join = fn_.newBlock();
        int elseB = s.elseS ? fn_.newBlock() : join;
        branch(lowerExpr(*s.expr), thenB, elseB);
        cur_ = thenB;
        lowerStmt(*s.thenS);
        jump(join);
        if (s.elseS) {
          cur_ = elseB;
          lowerStmt(*s.elseS);
          jump(join);
        }
        cur_ = join;
        return;
      }
      case StmtKind::While: {
        int head = fn_.newBlock(), body = fn_.newBlock(), exit = fn_.newBlock();
        jump(head);
        cur_ = head;
        branch(lowerExpr(*s.expr), body, exit);
        cur_ = body;
        loops_.push_back({exit, head});
        lowerStmt(*s.thenS);
        loops_.pop_back();
        jump(head);
        cur_ = exit;
        return;
      }
      case StmtKind::For: {
        scopes_.emplace_back();
        if (s.init) lowerStmt(*s.init);
        int head = fn_.newBlock(), body = fn_.newBlock(), step = fn_.newBlock(), exit = fn_.newBlock();
        jump(head);
        cur_ = head;
        if (s.expr) branch(lowerExpr(*s.expr), body, exit);
        else jump(body);
        cur_ = body;
        loops_.push_back({exit, step});
        lowerStmt(*s.thenS);
        loops_.pop_back();
        jump(step);
        cur_ = step;
        if (s.step) lowerExpr(*s.step);
        jump(head);
        cur_ = exit;
        scopes_.pop_back();
        return;
      }
      case StmtKind::Return: {
        Inst r;
        r.op = Op::Ret;
        r.args.push_back(s.expr ? lowerExpr(*s.expr) : constant(0));
        emit(r);
        return;
      }
      case StmtKind::Break:
      case StmtKind::Continue:
        if (loops_.empty()) throw CompileError(s.line, std::string(s.kind == StmtKind::Break ? "break" : "continue") + " outside a loop");
        jump(s.kind == StmtKind::Break ? loops_.back().breakTo : loops_.back().continueTo);
        return;
    }
  }
};

}  // namespace

Module generateIr(const Program& program) {
  std::map<std::string, int> arity;
  std::map<std::string, bool> defined;
  for (const auto& f : program.functions) {
    if (f.name == "print") throw CompileError(f.line, "'print' is a built-in function");
    auto it = arity.find(f.name);
    if (it != arity.end() && it->second != static_cast<int>(f.params.size()))
      throw CompileError(f.line, "conflicting declarations of '" + f.name + "'");
    arity[f.name] = static_cast<int>(f.params.size());
    if (f.body) {
      if (defined[f.name]) throw CompileError(f.line, "redefinition of '" + f.name + "'");
      defined[f.name] = true;
    }
  }
  if (!defined.count("main")) throw CompileError(0, "no 'main' function");
  Module m;
  for (const auto& f : program.functions) {
    if (f.params.size() > 6) throw CompileError(f.line, "at most 6 parameters are supported");
    if (!f.body) continue;
    FunctionLowering lower(f, arity);
    m.functions.push_back(lower.run());
  }
  for (const auto& [name, n] : arity)
    if (!defined.count(name)) throw CompileError(0, "function '" + name + "' is declared but never defined");
  return m;
}

}  // namespace minicc
