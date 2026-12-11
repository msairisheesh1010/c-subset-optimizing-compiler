// main.cpp - minicc driver: parse, lower, optimize, allocate, emit, link.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "codegen.h"
#include "irgen.h"
#include "opt.h"
#include "parser.h"
#include "ssa.h"

namespace {

void usage() {
  std::cerr << "usage: minicc [-O0|-O1] [-S] [-o OUT] [--emit-ir] [--stats] FILE.c\n"
               "  -O0        no optimization; every value lives on the stack (baseline)\n"
               "  -O1        SSA optimizations + graph-colouring register allocation (default)\n"
               "  -S         write assembly to OUT (default a.s) and stop\n"
               "  -o OUT     output file (default a.out)\n"
               "  --emit-ir  print the IR after each stage to stderr\n"
               "  --stats    print optimization and code-generation statistics to stderr\n";
}

std::string shellQuote(const std::string& s) {
  std::string r = "'";
  for (char c : s) {
    if (c == '\'') r += "'\\''";
    else r += c;
  }
  return r + "'";
}

}  // namespace

int main(int argc, char** argv) {
  bool optimize = true, asmOnly = false, emitIr = false, stats = false;
  std::string output, input;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "-O0") optimize = false;
    else if (a == "-O1" || a == "-O2") optimize = true;
    else if (a == "-S") asmOnly = true;
    else if (a == "--emit-ir") emitIr = true;
    else if (a == "--stats") stats = true;
    else if (a == "-o" && i + 1 < argc) output = argv[++i];
    else if (a == "-h" || a == "--help") { usage(); return 0; }
    else if (!a.empty() && a[0] == '-') { usage(); return 2; }
    else input = a;
  }
  if (input.empty()) {
    usage();
    return 2;
  }
  if (output.empty()) output = asmOnly ? "a.s" : "a.out";

  std::ifstream in(input);
  if (!in) {
    std::cerr << "minicc: cannot open " << input << "\n";
    return 1;
  }
  std::stringstream src;
  src << in.rdbuf();

  std::ostringstream assembly;
  minicc::OptStats optStats;
  minicc::CodegenStats cgStats;
  size_t irBefore = 0, irAfter = 0;
  try {
    minicc::Module module = minicc::generateIr(minicc::parseProgram(src.str()));
    assembly << "\t.text\n";
    for (minicc::Function& f : module.functions) {
      if (emitIr) { std::cerr << "--- lowered\n"; minicc::print(f, std::cerr); }
      if (optimize) {
        minicc::mem2reg(f);
        irBefore += minicc::countInstructions(f);
        if (emitIr) { std::cerr << "--- ssa\n"; minicc::print(f, std::cerr); }
        minicc::optimize(f, optStats);
        irAfter += minicc::countInstructions(f);
        if (emitIr) { std::cerr << "--- optimized\n"; minicc::print(f, std::cerr); }
        minicc::outOfSsa(f);
        if (emitIr) { std::cerr << "--- out of ssa\n"; minicc::print(f, std::cerr); }
      }
      minicc::emitFunction(f, optimize, assembly, cgStats);
    }
    minicc::emitRuntime(assembly);
    assembly << "\t.section .note.GNU-stack,\"\",@progbits\n";
  } catch (const std::exception& e) {
    std::cerr << input << ": error: " << e.what() << "\n";
    return 1;
  }

  if (stats) {
    if (optimize) {
      std::cerr << "IR instructions (SSA): " << irBefore << " -> " << irAfter << " after optimization\n";
      optStats.print(std::cerr);
    }
    std::cerr << "assembly instructions: " << cgStats.instructions << "\n"
              << "stack-memory operands: " << cgStats.memoryOperands << "\n"
              << "stack slots:           " << cgStats.stackSlots << "\n";
    if (optimize)
      std::cerr << "registers used:        " << cgStats.registersUsed << " (summed over functions)\n"
                << "moves coalesced:       " << cgStats.movesEliminated << "\n";
  }

  std::string asmPath = asmOnly ? output : output + ".s";
  {
    std::ofstream out(asmPath);
    if (!out) {
      std::cerr << "minicc: cannot write " << asmPath << "\n";
      return 1;
    }
    out << assembly.str();
  }
  if (asmOnly) return 0;
  std::string cmd = "cc -o " + shellQuote(output) + " " + shellQuote(asmPath);
  int rc = std::system(cmd.c_str());
  std::remove(asmPath.c_str());
  if (rc != 0) {
    std::cerr << "minicc: assembler/linker failed\n";
    return 1;
  }
  return 0;
}
