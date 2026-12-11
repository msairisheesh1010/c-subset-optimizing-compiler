// opt.h - SSA optimization passes.
#pragma once

#include <cstddef>
#include <ostream>

#include "ir.h"

namespace minicc {

struct OptStats {
  size_t constantsFolded = 0;    // instructions replaced by a constant
  size_t copiesRemoved = 0;      // copies and trivial phis propagated away
  size_t algebraic = 0;          // x+0, x*1, x-x ... simplified
  size_t branchesFolded = 0;     // conditional branches on constants
  size_t blocksRemoved = 0;      // unreachable blocks deleted
  size_t deadRemoved = 0;        // instructions whose results were unused
  size_t cseRemoved = 0;         // redundant computations replaced
  size_t hoisted = 0;            // loop-invariant instructions moved out
  void print(std::ostream& os) const;
};

// Sparse-style constant propagation with copy propagation, algebraic
// simplification and branch folding, iterated to a fixed point.
bool simplify(Function& f, OptStats& st);
// Mark-and-sweep removal of instructions whose values are never used.
bool deadCodeElimination(Function& f, OptStats& st);
// Dominator-scoped value numbering (global common-subexpression elimination).
bool commonSubexpressionElimination(Function& f, OptStats& st);
// Moves loop-invariant pure instructions into a loop preheader.
bool loopInvariantCodeMotion(Function& f, OptStats& st);

// Runs all passes until nothing changes.
void optimize(Function& f, OptStats& st);

}  // namespace minicc
