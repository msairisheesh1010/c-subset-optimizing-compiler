// codegen.h - Register allocation and x86-64 (System V, AT&T syntax) output.
#pragma once

#include <cstddef>
#include <ostream>

#include "ir.h"

namespace minicc {

struct CodegenStats {
  size_t instructions = 0;     // assembly instructions emitted
  size_t memoryOperands = 0;   // instructions that touch a stack slot (spill traffic)
  size_t stackSlots = 0;       // 8-byte slots for spilled values and variables
  size_t registersUsed = 0;    // distinct allocatable registers assigned
  size_t movesEliminated = 0;  // copies whose source and destination share a register
};

// With optimize=false every value and variable lives in its own stack slot
// (the -O0 baseline). With optimize=true values are assigned registers by a
// Chaitin-Briggs graph-colouring allocator; constants become immediates.
void emitFunction(const Function& f, bool optimize, std::ostream& os, CodegenStats& st);
void emitRuntime(std::ostream& os);

}  // namespace minicc
