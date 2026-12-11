// irgen.h - Lowers the AST to IR (with Load/Store for local variables).
#pragma once

#include "ast.h"
#include "ir.h"

namespace minicc {

// Also performs semantic checks: undeclared variables, redeclarations,
// unknown functions, wrong argument counts, break/continue outside loops.
Module generateIr(const Program& program);

}  // namespace minicc
