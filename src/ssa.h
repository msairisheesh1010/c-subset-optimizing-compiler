// ssa.h - Dominator analysis, SSA construction (mem2reg) and SSA destruction.
#pragma once

#include <vector>

#include "ir.h"

namespace minicc {

// Immediate dominators by the Cooper-Harvey-Kennedy iterative algorithm.
struct DominatorTree {
  std::vector<int> idom;                   // idom[entry] == entry; -1 for dead blocks
  std::vector<std::vector<int>> children;  // dominator-tree children
  std::vector<int> rpoIndex;

  explicit DominatorTree(const Function& f);
  bool dominates(int a, int b) const;  // does block a dominate block b?
};

// Dominance frontier of every block (Cytron et al.).
std::vector<std::vector<int>> dominanceFrontiers(const Function& f, const DominatorTree& dt);

// Promotes Load/Store variables to SSA values, inserting minimal Phis at
// iterated dominance frontiers and renaming along the dominator tree.
void mem2reg(Function& f);

// Replaces Phis with Copies on incoming edges (splitting critical edges
// first). Copies go through fresh temporaries so phis that read each other
// (the "swap problem") stay correct.
void outOfSsa(Function& f);

}  // namespace minicc
