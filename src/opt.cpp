// opt.cpp - SSA optimizations: constant/copy propagation, algebraic
// simplification, branch folding, dead-code elimination, global value
// numbering (CSE) and loop-invariant code motion.
#include "opt.h"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <tuple>

#include "ssa.h"

namespace minicc {

void OptStats::print(std::ostream& os) const {
  os << "  constants folded:      " << constantsFolded << "\n"
     << "  copies propagated:     " << copiesRemoved << "\n"
     << "  algebraic simplified:  " << algebraic << "\n"
     << "  branches folded:       " << branchesFolded << "\n"
     << "  blocks removed:        " << blocksRemoved << "\n"
     << "  dead code removed:     " << deadRemoved << "\n"
     << "  CSE eliminated:        " << cseRemoved << "\n"
     << "  loop-invariant hoisted:" << " " << hoisted << "\n";
}

namespace {

// Rewrites every use of a value through 'alias' (following chains).
void applyAliases(Function& f, std::vector<int>& alias) {
  auto resolve = [&](int v) {
    while (v >= 0 && v < static_cast<int>(alias.size()) && alias[v] >= 0) v = alias[v];
    return v;
  };
  for (Block& b : f.blocks)
    for (Inst& in : b.insts)
      for (int& a : in.args) a = resolve(a);
}

bool fold(Op op, int64_t a, int64_t b, int64_t& out) {
  uint64_t ua = static_cast<uint64_t>(a), ub = static_cast<uint64_t>(b);
  switch (op) {
    case Op::Add: out = static_cast<int64_t>(ua + ub); return true;
    case Op::Sub: out = static_cast<int64_t>(ua - ub); return true;
    case Op::Mul: out = static_cast<int64_t>(ua * ub); return true;
    case Op::Div:
    case Op::Mod:
      if (b == 0 || (a == INT64_MIN && b == -1)) return false;  // leave the trap to run time
      out = op == Op::Div ? a / b : a % b;
      return true;
    case Op::And: out = a & b; return true;
    case Op::Or: out = a | b; return true;
    case Op::Xor: out = a ^ b; return true;
    case Op::Shl: out = static_cast<int64_t>(ua << (ub & 63)); return true;  // x86 masks the count
    case Op::Shr: out = a >> (ub & 63); return true;                         // arithmetic shift
    case Op::Eq: out = a == b; return true;
    case Op::Ne: out = a != b; return true;
    case Op::Lt: out = a < b; return true;
    case Op::Le: out = a <= b; return true;
    case Op::Gt: out = a > b; return true;
    case Op::Ge: out = a >= b; return true;
    default: return false;
  }
}

void makeConst(Inst& in, int64_t v) {
  in.op = Op::Const;
  in.imm = v;
  in.args.clear();
  in.phiPreds.clear();
}

}  // namespace

// --------------------------------------------------------------- simplify

bool simplify(Function& f, OptStats& st) {
  bool any = false;
  for (int round = 0; round < 100; ++round) {
    bool changed = false;
    std::vector<int> alias(f.numValues, -1);
    std::vector<char> isConst(f.numValues, 0);
    std::vector<int64_t> cval(f.numValues, 0);
    for (const Block& b : f.blocks) {
      if (b.dead) continue;
      for (const Inst& in : b.insts)
        if (in.op == Op::Const) {
          isConst[in.dst] = 1;
          cval[in.dst] = in.imm;
        }
    }
    auto known = [&](int v, int64_t& out) {
      if (v < 0 || !isConst[v]) return false;
      out = cval[v];
      return true;
    };

    for (Block& b : f.blocks) {
      if (b.dead) continue;
      std::vector<Inst> kept;
      kept.reserve(b.insts.size());
      for (Inst in : b.insts) {
        int64_t x = 0, y = 0;
        if (in.op == Op::Copy) {
          alias[in.dst] = in.args[0];
          ++st.copiesRemoved;
          changed = true;
          continue;
        }
        if (in.op == Op::Phi) {
          // phi(v, v, self...) == v
          int same = -1;
          bool trivial = true;
          for (int a : in.args) {
            if (a == in.dst || a == same) continue;
            if (same != -1) { trivial = false; break; }
            same = a;
          }
          if (trivial && same != -1) {
            alias[in.dst] = same;
            ++st.copiesRemoved;
            changed = true;
            continue;
          }
          // phi of equal constants
          bool allConst = !in.args.empty();
          int64_t v0 = 0;
          for (size_t k = 0; k < in.args.size() && allConst; ++k) {
            int64_t v;
            if (!known(in.args[k], v) || (k && v != v0)) allConst = false;
            if (k == 0) v0 = v;
          }
          if (allConst) {
            makeConst(in, v0);
            isConst[in.dst] = 1;
            cval[in.dst] = v0;
            ++st.constantsFolded;
            changed = true;
          }
          kept.push_back(in);
          continue;
        }
        if (isBinary(in.op)) {
          bool ka = known(in.args[0], x), kb = known(in.args[1], y);
          int64_t r;
          if (ka && kb && fold(in.op, x, y, r)) {
            makeConst(in, r);
            isConst[in.dst] = 1;
            cval[in.dst] = r;
            ++st.constantsFolded;
            changed = true;
            kept.push_back(in);
            continue;
          }
          // Algebraic identities.
          int keep = -1;  // operand that is the result
          bool zero = false;
          int a = in.args[0], c = in.args[1];
          switch (in.op) {
            case Op::Add:
              if (kb && y == 0) keep = a;
              else if (ka && x == 0) keep = c;
              break;
            case Op::Sub:
              if (kb && y == 0) keep = a;
              else if (a == c) zero = true;
              break;
            case Op::Mul:
              if (kb && y == 1) keep = a;
              else if (ka && x == 1) keep = c;
              else if ((kb && y == 0) || (ka && x == 0)) zero = true;
              break;
            case Op::Div:
              if (kb && y == 1) keep = a;
              break;
            case Op::And:
              if ((kb && y == 0) || (ka && x == 0)) zero = true;
              else if ((kb && y == -1) || a == c) keep = a;
              else if (ka && x == -1) keep = c;
              break;
            case Op::Or:
              if ((kb && y == 0) || a == c) keep = a;
              else if (ka && x == 0) keep = c;
              break;
            case Op::Xor:
              if (kb && y == 0) keep = a;
              else if (ka && x == 0) keep = c;
              else if (a == c) zero = true;
              break;
            case Op::Shl:
            case Op::Shr:
              if (kb && (y & 63) == 0) keep = a;
              break;
            default:
              break;
          }
          if (keep >= 0) {
            alias[in.dst] = keep;
            ++st.algebraic;
            changed = true;
            continue;
          }
          if (zero) {
            makeConst(in, 0);
            isConst[in.dst] = 1;
            ++st.algebraic;
            changed = true;
          }
          kept.push_back(in);
          continue;
        }
        if ((in.op == Op::Neg || in.op == Op::Not) && known(in.args[0], x)) {
          makeConst(in, in.op == Op::Neg ? static_cast<int64_t>(0 - static_cast<uint64_t>(x)) : ~x);
          isConst[in.dst] = 1;
          cval[in.dst] = in.imm;
          ++st.constantsFolded;
          changed = true;
          kept.push_back(in);
          continue;
        }
        if (in.op == Op::CondBr) {
          if (known(in.args[0], x) || in.t == in.f) {
            int target = (in.t == in.f || x != 0) ? in.t : in.f;
            Inst br;
            br.op = Op::Br;
            br.t = target;
            kept.push_back(br);
            ++st.branchesFolded;
            changed = true;
            continue;
          }
        }
        kept.push_back(in);
      }
      b.insts.swap(kept);
    }
    applyAliases(f, alias);
    size_t deadBefore = std::count_if(f.blocks.begin(), f.blocks.end(), [](const Block& b) { return b.dead; });
    rebuildCfg(f);
    size_t deadAfter = std::count_if(f.blocks.begin(), f.blocks.end(), [](const Block& b) { return b.dead; });
    st.blocksRemoved += deadAfter - deadBefore;
    if (deadAfter != deadBefore) changed = true;
    if (!changed) break;
    any = true;
  }
  return any;
}

// ------------------------------------------------------- dead code removal

bool deadCodeElimination(Function& f, OptStats& st) {
  std::vector<std::pair<int, int>> def(f.numValues, {-1, -1});
  for (const Block& b : f.blocks) {
    if (b.dead) continue;
    for (size_t i = 0; i < b.insts.size(); ++i)
      if (b.insts[i].dst >= 0) def[b.insts[i].dst] = {b.id, static_cast<int>(i)};
  }
  std::vector<char> live(f.numValues, 0);
  std::vector<int> work;
  auto markArgs = [&](const Inst& in) {
    for (int a : in.args)
      if (a >= 0 && !live[a]) {
        live[a] = 1;
        work.push_back(a);
      }
  };
  for (const Block& b : f.blocks) {
    if (b.dead) continue;
    for (const Inst& in : b.insts) {
      if (!isPure(in.op)) {  // side effects, control flow, possible traps
        if (in.dst >= 0) live[in.dst] = 1;
        markArgs(in);
      }
    }
  }
  while (!work.empty()) {
    int v = work.back();
    work.pop_back();
    auto [bid, idx] = def[v];
    if (bid >= 0) markArgs(f.blocks[bid].insts[idx]);
  }
  bool changed = false;
  for (Block& b : f.blocks) {
    if (b.dead) continue;
    auto it = std::remove_if(b.insts.begin(), b.insts.end(), [&](const Inst& in) {
      return isPure(in.op) && in.dst >= 0 && !live[in.dst];
    });
    size_t removed = static_cast<size_t>(b.insts.end() - it);
    if (removed) {
      st.deadRemoved += removed;
      changed = true;
      b.insts.erase(it, b.insts.end());
    }
  }
  return changed;
}

// ------------------------------------------------- global value numbering

bool commonSubexpressionElimination(Function& f, OptStats& st) {
  rebuildCfg(f);
  DominatorTree dt(f);
  using Key = std::tuple<int, int64_t, std::vector<int>>;
  std::map<Key, int> table;
  std::vector<int> alias(f.numValues, -1);
  bool changed = false;
  auto resolve = [&](int v) {
    while (v >= 0 && alias[v] >= 0) v = alias[v];
    return v;
  };

  std::function<void(int)> walk = [&](int bid) {
    Block& b = f.blocks[bid];
    std::vector<Key> added;
    std::vector<Inst> kept;
    for (Inst& in : b.insts) {
      for (int& a : in.args) a = resolve(a);
      bool candidate = isPure(in.op) && in.op != Op::Phi && in.op != Op::Copy && in.dst >= 0;
      if (!candidate) {
        kept.push_back(in);
        continue;
      }
      std::vector<int> args = in.args;
      if (isCommutative(in.op)) std::sort(args.begin(), args.end());
      Key k{static_cast<int>(in.op), in.imm, args};
      auto it = table.find(k);
      if (it != table.end()) {
        alias[in.dst] = it->second;  // an identical value dominates this one
        ++st.cseRemoved;
        changed = true;
        continue;
      }
      table[k] = in.dst;
      added.push_back(k);
      kept.push_back(in);
    }
    b.insts.swap(kept);
    for (int c : dt.children[bid]) walk(c);
    for (const Key& k : added) table.erase(k);  // leave this dominator subtree
  };
  walk(0);
  applyAliases(f, alias);
  return changed;
}

// ---------------------------------------------- loop-invariant code motion

namespace {

// Creates (or finds) a single preheader for 'header' whose only successor is
// the header. Returns its id.
int ensurePreheader(Function& f, int header, const std::set<int>& loop) {
  std::vector<int> outside;
  for (int p : f.blocks[header].preds)
    if (!loop.count(p)) outside.push_back(p);
  if (outside.size() == 1 && f.blocks[outside[0]].succs.size() == 1) return outside[0];

  int pre = f.newBlock();
  // Phis in the header: entries from outside the loop move to a new phi in
  // the preheader (or straight through if there is only one).
  Block& h = f.blocks[header];
  std::vector<Inst> prePhis;
  for (Inst& in : h.insts) {
    if (in.op != Op::Phi) break;
    std::vector<int> args, preds, outArgs, outPreds;
    for (size_t k = 0; k < in.args.size(); ++k) {
      if (loop.count(in.phiPreds[k])) {
        args.push_back(in.args[k]);
        preds.push_back(in.phiPreds[k]);
      } else {
        outArgs.push_back(in.args[k]);
        outPreds.push_back(in.phiPreds[k]);
      }
    }
    int incoming;
    if (outArgs.size() == 1) {
      incoming = outArgs[0];
    } else {
      Inst phi;
      phi.op = Op::Phi;
      phi.dst = f.newValue();
      phi.args = outArgs;
      phi.phiPreds = outPreds;
      prePhis.push_back(phi);
      incoming = phi.dst;
    }
    args.push_back(incoming);
    preds.push_back(pre);
    in.args = args;
    in.phiPreds = preds;
  }
  Block& p = f.blocks[pre];
  p.insts = prePhis;
  Inst br;
  br.op = Op::Br;
  br.t = header;
  p.insts.push_back(br);
  for (int o : outside) {
    Inst& t = f.blocks[o].insts.back();
    if (t.t == header) t.t = pre;
    if (t.f == header) t.f = pre;
  }
  rebuildCfg(f);
  return pre;
}

}  // namespace

bool loopInvariantCodeMotion(Function& f, OptStats& st) {
  rebuildCfg(f);
  bool changed = false;
  // Collect natural loops (one per header, merging back edges).
  std::map<int, std::set<int>> loops;
  {
    DominatorTree dt(f);
    for (const Block& b : f.blocks) {
      if (b.dead) continue;
      for (int s : b.succs) {
        if (!dt.dominates(s, b.id)) continue;  // not a back edge
        std::set<int>& body = loops[s];
        body.insert(s);
        std::vector<int> work = {b.id};
        while (!work.empty()) {
          int x = work.back();
          work.pop_back();
          if (!body.insert(x).second) continue;
          for (int p : f.blocks[x].preds) work.push_back(p);
        }
      }
    }
  }
  // Inner loops first (smaller bodies), so values can climb outwards.
  std::vector<std::pair<int, std::set<int>>> order(loops.begin(), loops.end());
  std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second.size() < b.second.size(); });

  for (auto& [header, body] : order) {
    if (f.blocks[header].dead) continue;
    std::vector<int> defBlock(f.numValues, -1);
    for (const Block& b : f.blocks) {
      if (b.dead) continue;
      for (const Inst& in : b.insts)
        if (in.dst >= 0) defBlock[in.dst] = b.id;
    }
    std::vector<char> invariant(f.numValues, 0);
    auto outsideOrInvariant = [&](int v) { return !body.count(defBlock[v]) || invariant[v]; };

    std::vector<Inst> hoist;
    bool grew = true;
    while (grew) {
      grew = false;
      for (int bid : body) {
        Block& b = f.blocks[bid];
        std::vector<Inst> kept;
        for (Inst& in : b.insts) {
          bool movable = isPure(in.op) && in.op != Op::Phi && in.op != Op::Param &&
                         in.dst >= 0 && std::all_of(in.args.begin(), in.args.end(), outsideOrInvariant);
          if (movable) {
            invariant[in.dst] = 1;
            hoist.push_back(in);
            grew = true;
          } else {
            kept.push_back(in);
          }
        }
        b.insts.swap(kept);
      }
    }
    if (hoist.empty()) continue;
    int pre = ensurePreheader(f, header, body);
    Block& p = f.blocks[pre];
    p.insts.insert(p.insts.end() - 1, hoist.begin(), hoist.end());
    st.hoisted += hoist.size();
    changed = true;
  }
  return changed;
}

void optimize(Function& f, OptStats& st) {
  for (int round = 0; round < 8; ++round) {
    size_t before = countInstructions(f);
    bool c = false;
    c |= simplify(f, st);
    c |= commonSubexpressionElimination(f, st);
    c |= loopInvariantCodeMotion(f, st);
    c |= simplify(f, st);
    c |= deadCodeElimination(f, st);
    if (!c && countInstructions(f) == before) break;
  }
}

}  // namespace minicc
