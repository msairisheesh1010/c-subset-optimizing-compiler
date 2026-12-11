# minicc: an optimizing compiler for a C subset, in C++17

`minicc` compiles **MiniC**, a small subset of C, to x86-64 assembly. It
assembles and links the result with the system `cc`. The pipeline is a
textbook optimizing compiler:

```
source ─► lexer ─► recursive-descent parser ─► AST ─► IR (CFG, Load/Store)
       ─► mem2reg (SSA, minimal phis) ─► optimizations ─► out-of-SSA
       ─► liveness + interference graph ─► graph-colouring register allocation
       ─► x86-64 (System V ABI, AT&T syntax) ─► cc
```

```
$ ./build/minicc tests/powmod.c -o powmod && ./powmod
24
136318165
1
9
125
$ ./build/minicc --stats bench/loops.c -o loops
IR instructions (SSA): 53 -> 37 after optimization
  dead code removed:     5
  CSE eliminated:        11
  loop-invariant hoisted: 10
assembly instructions: 73
...
```

## The language

- One type, `int`, which is a 64-bit signed integer with wrapping arithmetic.
- Functions with up to 6 parameters, recursion and forward declarations.
- Local variables with block scope and shadowing. Uninitialized locals read as 0.
- Statements: `if/else`, `while`, `for` (including `for(;;)`), `break`,
  `continue`, `return` and blocks.
- Expressions: `+ - * / % & | ^ << >> == != < <= > >= && || ! ~`, unary
  `-`, `?:`, assignment and compound assignment (`+=` ... `>>=`), and
  prefix/postfix `++` and `--`.
- `print(x)` is built in and writes `x` followed by a newline.

Every MiniC program is also a valid C program when compiled with
`#define int long`. The fuzzer uses this to compare minicc against gcc.

## Pipeline

| Stage | File | What it does |
|---|---|---|
| Front end | `src/parser.*` | Tokenizer and recursive-descent parser with precedence climbing |
| Lowering | `src/irgen.*` | Semantic checks (scopes, arity, `break` placement) and lowering to a control-flow graph. Locals become Load/Store slots, and `&&`, `\|\|` and `?:` become control flow |
| SSA | `src/ssa.*` | Cooper-Harvey-Kennedy dominators, dominance frontiers, Cytron phi placement and renaming along the dominator tree. Out-of-SSA splits critical edges and replaces phis with copies through temporaries, which avoids the swap problem |
| Optimizer | `src/opt.*` | See below. All passes run in a loop until nothing changes |
| Back end | `src/codegen.*` | Liveness dataflow, interference graph, Chaitin-Briggs colouring over 10 registers, copy coalescing by register preference, constant rematerialization as immediates, and compare-and-branch fusion |

### Optimizations (on SSA)

- **Constant propagation and folding**, including phis whose inputs are all the same constant
- **Copy propagation** and removal of trivial phis
- **Algebraic simplification**: `x+0`, `x*1`, `x*0`, `x-x`, `x^x`, `x&-1` and similar
- **Branch folding** on constant conditions, then removal of unreachable blocks
- **Dead-code elimination**: mark-and-sweep from side-effecting instructions
- **Global common-subexpression elimination**: value numbering scoped to the dominator tree, with commutative operands normalized
- **Loop-invariant code motion**: finds natural loops from back edges, creates preheaders (merging phis when needed), and hoists inner loops first so values can move out through several levels. Division is never hoisted because it can trap.

### Register allocation

- **Registers:** `%rbx` and `%r12`-`%r15` are callee-saved, so values that live across a call may only use those. `%rsi`, `%rdi`, `%r8`-`%r10` are caller-saved and go to values that don't cross a call. `%rax`, `%rdx`, `%rcx` and `%r11` are kept as scratch for division, shifts and memory-to-memory moves.
- **Colouring:** a node is simplified when its degree is below K. If none qualifies, the highest-degree node is pushed optimistically. A node that gets no colour during select is spilled to a stack slot.
- **Arguments:** incoming arguments are saved first, then loaded into their assigned locations. This way no register is clobbered before it has been read.

## Build and test

```
cmake -S . -B build && cmake --build build -j
ctest --test-dir build --output-on-failure
./build/minicc [-O0|-O1] [-S] [-o out] [--emit-ir] [--stats] prog.c
```

- `--emit-ir` prints the IR after lowering, after SSA construction, after
  optimization and after out-of-SSA.
- `-O0` skips SSA and the optimizer and keeps every value in a stack slot.
  It is the baseline for the measurements below.

Testing is in three layers:

1. **Regression suite** (`tests/`): 13 programs, each run at both `-O0` and `-O1`.
   They cover recursion, Ackermann, primes, Collatz, short-circuit side
   effects, shadowing, `break`/`continue`, every operator, six-argument
   calls, register pressure with spills, LICM and 64-bit wrap-around. There
   are also 6 programs that must be rejected with a specific error.
   Expected outputs were produced by gcc.
2. **Differential fuzzing** (`scripts/fuzz.py`): generates random,
   well-defined programs with nested loops, `break`/`continue`, calls,
   compound assignments and guarded division and shifts. It compiles each
   one with `minicc -O0`, `minicc -O1` and `gcc -fwrapv`, and requires all
   three outputs to be identical.
3. **Benchmarks** (`scripts/bench.sh`): checks that `-O0` and `-O1` give
   the same output, and measures the difference.

## Results

Measured on a 2-vCPU Linux VM. `bash scripts/bench.sh` prints this table:

```
program       asm instr O0/O1 mem operands O0/O1   time O0/O1 (s)   speedup
collatz                124/66               99/5      0.174/0.090     1.93x
fib                     68/53               42/4      0.024/0.019     1.26x
loops                  162/73              134/8      0.057/0.006     9.50x
primes                 152/77              110/4      0.031/0.029     1.07x
```

Across all test and benchmark programs:

- **IR:** the SSA optimizations cut IR instructions by **26%** (976 → 726).
- **Code size:** `-O1` emits **48% fewer** assembly instructions than `-O0` (3173 → 1639).
- **Stack traffic:** instructions that touch the stack fall by **94%** (2408 → 136), because values live in registers.
- **Fuzzing:** `python3 scripts/fuzz.py --minicc build/minicc --count 300 --seed 7`
  checked 296 random programs at both levels against gcc with **0 mismatches**.
  4 programs were skipped because their reference run took too long.
- **Speed:** runtime improves by 1.07x (`primes`, dominated by `idiv`) up to 9.5x (`loops`, where CSE and LICM remove most of the inner-loop work).

## Limitations

- `int` is the only type: no arrays, pointers, globals or structs.
- Functions take at most 6 arguments, all passed in registers.
- No inlining or strength reduction. The register allocator spills whole
  live ranges instead of splitting them.
