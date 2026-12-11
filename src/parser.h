// parser.h - Lexer and recursive-descent parser for MiniC.
#pragma once

#include <stdexcept>
#include <string>

#include "ast.h"

namespace minicc {

struct CompileError : std::runtime_error {
  CompileError(int line, const std::string& msg)
      : std::runtime_error(line > 0 ? "line " + std::to_string(line) + ": " + msg : msg) {}
};

Program parseProgram(const std::string& source);

}  // namespace minicc
