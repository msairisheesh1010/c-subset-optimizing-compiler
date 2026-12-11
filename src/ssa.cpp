// ssa.cpp - Dominators, mem2reg and out-of-SSA translation.
#include "ssa.h"

#include <algorithm>
#include <functional>
#include <map>
#include <set>

namespace minicc {

// ------------------------------------------------------------------ dominators

DominatorTree::DominatorTree(const Function& f) {
  const size_t n = f.blocks.size();
  idom.assign(n, -1);
  children.assign(n, {});
  rpoIndex.assign(n, -1);
  std::vector<int> rpo = reversePostOrder(f);
  for (size_t i = 0; i < rpo.size(); ++i) rpoIndex[rpo[i]] = static_cast<int>(i);

  auto intersect = [&](int a, int b) {
    while (a != b) {
      while (rpoIndex[a] > rpoIndex[b]) a = idom[a];
      while (rpoIndex[b] > rpoIndex[a]) b = idom[b];
    }
    return a;
  };

  idom[0] = 0;
  bool changed = true;
  while (changed) {
    changed = false;
    for (size_t i = 1; i < rpo.size(); ++i) {
      int b = rpo[i];
      int newIdom = -1;
      for (int p : f.blocks[b].preds) {
        if (idom[p] == -1) continue;  // not processed yet
        newIdom = newIdom == -1 ? p : intersect(p, newIdom);
      }
      if (newIdom != idom[b]) {
        idom[b] = newIdom;
        changed = true;
      }
    }
  }
  for (int b : rpo)
    if (b != 0) children[idom[b]].push_back(b);
}

bool DominatorTree::dominates(int a, int b) const {
  if (idom[b] == -1) return false;
  while (true) {
    if (a == b) return true;
    if (b == 0) return false;
    b = idom[b];
  }
}

std::vector<std::vector<int>> dominanceFrontiers(const Function& f, const DominatorTree& dt) {
  std::vector<std::vector<int>> df(f.blocks.size());
  for (const Block& b : f.blocks) {
    if (b.dead || b.preds.size() < 2) continue;
    for (int p : b.preds) {
      int runner = p;
      while (runner != dt.idom[b.id]) {
        if (std::find(df[runner].begin(), df[runner].end(), b.id) == df[runner].end()) df[runner].push_back(b.id);
        runner = dt.idom[runner];
      }
    }
  }
  return df;
}

// --------------------------------------------------------------------- mem2reg

void mem2reg(Function& f) {
  rebuildCfg(f);
  DominatorTree dt(f);
  auto df = dominanceFrontiers(f, dt);
  const int nVars = f.numVars;

  // 1. Phi placement at the iterated dominance frontier of each variable's stores.
  std::vector<std::set<int>> defBlocks(nVars);
  for (const Block& b : f.blocks) {
    if (b.dead) continue;
    for (const Inst& in : b.insts)
      if (in.op == Op::Store) defBlocks[in.var].insert(b.id);
  }
  std::vector<std::vector<Inst>> newPhis(f.blocks.size());
  for (int v = 0; v < nVars; ++v) {
    std::set<int> hasPhi;
    std::vector<int> work(defBlocks[v].begin(), defBlocks[v].end());
    while (!work.empty()) {
      int b = work.back();
      work.pop_back();
      for (int d : df[b]) {
        if (hasPhi.insert(d).second) {
          Inst phi;
          phi.op = Op::Phi;
          phi.var = v;
          phi.dst = f.newValue();
          newPhis[d].push_back(phi);
          if (!defBlocks[v].count(d)) work.push_back(d);
        }
      }
    }
  }
  for (Block& b : f.blocks)
    if (!newPhis[b.id].empty()) b.insts.insert(b.insts.begin(), newPhis[b.id].begin(), newPhis[b.id].end());

  // Reading a variable that was never written yields 0.
  Inst undefConst;
  undefConst.op = Op::Const;
  undefConst.imm = 0;
  undefConst.dst = f.newValue();
  const int undef = undefConst.dst;
  f.blocks[0].insts.insert(f.blocks[0].insts.begin(), undefConst);

  // 2. Renaming along the dominator tree.
  std::vector<std::vector<int>> stacks(nVars);
  std::vector<int> replace(f.numValues, -1);
  auto resolve = [&](int v) {
    while (v >= 0 && v < static_cast<int>(replace.size()) && replace[v] >= 0) v = replace[v];
    return v;
  };
  auto top = [&](int var) { return stacks[var].empty() ? undef : stacks[var].back(); };

  std::function<void(int)> rename = [&](int bid) {
    Block& b = f.blocks[bid];
    std::vector<int> pushed;
    std::vector<Inst> kept;
    kept.reserve(b.insts.size());
    for (Inst& in : b.insts) {
      for (int& a : in.args) a = resolve(a);
      if (in.op == Op::Phi && in.var >= 0) {  // phi placed for variable in.var
        stacks[in.var].push_back(in.dst);
        pushed.push_back(in.var);
        kept.push_back(in);
      } else if (in.op == Op::Load) {
        replace[in.dst] = top(in.var);
      } else if (in.op == Op::Store) {
        stacks[in.var].push_back(in.args[0]);
        pushed.push_back(in.var);
      } else {
        kept.push_back(in);
      }
    }
    b.insts.swap(kept);
    for (int s : b.succs) {
      for (Inst& in : f.blocks[s].insts) {
        if (in.op != Op::Phi || in.var < 0) continue;
        in.args.push_back(top(in.var));
        in.phiPreds.push_back(bid);
      }
    }
    for (int c : dt.children[bid]) rename(c);
    for (auto it = pushed.rbegin(); it != pushed.rend(); ++it) stacks[*it].pop_back();
  };
  rename(0);

  for (Block& b : f.blocks) {
    if (b.dead) continue;
    for (Inst& in : b.insts) {
      for (int& a : in.args) a = resolve(a);
      if (in.op == Op::Phi) in.var = -1;
    }
  }
}

// ---------------------------------------------------------------- out of SSA

void outOfSsa(Function& f) {
  rebuildCfg(f);
  // Split critical edges into blocks that contain phis.
  const size_t nBlocks = f.blocks.size();
  for (size_t bi = 0; bi < nBlocks; ++bi) {
    if (f.blocks[bi].dead) continue;
    bool hasPhi = !f.blocks[bi].insts.empty() && f.blocks[bi].insts[0].op == Op::Phi;
    if (!hasPhi || f.blocks[bi].preds.size() < 2) continue;
    std::vector<int> preds = f.blocks[bi].preds;
    for (int p : preds) {
      if (f.blocks[p].succs.size() < 2) continue;
      int mid = f.newBlock();
      Inst br;
      br.op = Op::Br;
      br.t = static_cast<int>(bi);
      f.blocks[mid].insts.push_back(br);
      Inst& term = f.blocks[p].insts.back();
      if (term.t == static_cast<int>(bi)) term.t = mid;
      if (term.f == static_cast<int>(bi)) term.f = mid;
      for (Inst& in : f.blocks[bi].insts) {
        if (in.op != Op::Phi) break;
        for (int& pp : in.phiPreds)
          if (pp == p) pp = mid;
      }
    }
  }
  rebuildCfg(f);

  // dst = phi(a from P, b from Q)  ==>  P: t = a   Q: t = b   here: dst = t
  for (Block& b : f.blocks) {
    if (b.dead) continue;
    std::vector<Inst> body;
    std::vector<Inst> headerCopies;
    for (Inst& in : b.insts) {
      if (in.op != Op::Phi) {
        body.push_back(in);
        continue;
      }
      int tmp = f.newValue();
      for (size_t k = 0; k < in.args.size(); ++k) {
        Block& pred = f.blocks[in.phiPreds[k]];
        Inst c;
        c.op = Op::Copy;
        c.dst = tmp;
        c.args.push_back(in.args[k]);
        pred.insts.insert(pred.insts.end() - 1, c);  // before the terminator
      }
      Inst c;
      c.op = Op::Copy;
      c.dst = in.dst;
      c.args.push_back(tmp);
      headerCopies.push_back(c);
    }
    headerCopies.insert(headerCopies.end(), body.begin(), body.end());
    b.insts.swap(headerCopies);
  }
}

}  // namespace minicc
