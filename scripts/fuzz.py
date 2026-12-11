#!/usr/bin/env python3
"""Differential fuzzer for minicc.

Generates random, well-defined MiniC programs (which are also valid C), then
checks that minicc -O0, minicc -O1 and gcc all print the same output.
MiniC's 'int' is 64-bit with wrapping arithmetic, so the reference build uses
'#define int long' and -fwrapv. Division and shifts are guarded so no program
has undefined behaviour.

usage: fuzz.py --minicc build/minicc [--count N] [--seed S] [--keep DIR]
"""
import argparse
import os
import random
import shutil
import subprocess
import sys
import tempfile

PRELUDE = '#include <stdio.h>\nlong print(long x) { printf("%ld\\n", x); return 0; }\n#define int long\n'


class Gen:
    def __init__(self, rng):
        self.r = rng
        self.funcs = []  # (name, arity) of functions defined so far
        self.loop_id = 0

    # In C, literals and the results of comparisons and ! are 32-bit 'int'
    # even with '#define int long'; the L suffix and '+ 0L' make them 64-bit
    # in the gcc reference build too. MiniC accepts both forms.
    def const(self):
        r = self.r.random()
        if r < 0.7:
            return f"{self.r.randint(0, 20)}L"
        if r < 0.9:
            return f"{self.r.randint(0, 100000)}L"
        return f"{self.r.randint(0, 2**40)}L"

    def expr(self, vars, depth=0):
        r = self.r.random()
        if depth >= 3 or r < 0.25:
            if vars and self.r.random() < 0.7:
                return self.r.choice(vars)
            return self.const()
        if r < 0.45:
            op = self.r.choice(["-", "~", "!"])
            if op == "!":
                return f"(!({self.expr(vars, depth + 1)}) + 0L)"
            return f"{op}({self.expr(vars, depth + 1)})"
        if r < 0.52:
            return f"({self.expr(vars, depth + 1)} ? {self.expr(vars, depth + 1)} : {self.expr(vars, depth + 1)})"
        a, b = self.expr(vars, depth + 1), self.expr(vars, depth + 1)
        op = self.r.choice(["+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>",
                            "==", "!=", "<", "<=", ">", ">=", "&&", "||"])
        if op in ("/", "%"):
            return f"({a} {op} (({b} & 15) + 1))"   # divisor in 1..16
        if op in ("<<", ">>"):
            return f"({a} {op} ({b} & 31))"          # shift count in 0..31
        if op in ("==", "!=", "<", "<=", ">", ">=", "&&", "||"):
            return f"(({a} {op} {b}) + 0L)"
        return f"({a} {op} {b})"

    def block(self, vars, depth, budget):
        lines = []
        local = list(vars)
        for _ in range(self.r.randint(1, budget)):
            lines += self.stmt(local, depth)
        return lines

    def stmt(self, vars, depth):
        ind = "  " * (depth + 1)
        r = self.r.random()
        if r < 0.15 or not vars:
            name = f"v{len(vars)}_{depth}_{self.r.randint(0, 999)}"
            line = f"{ind}int {name} = {self.expr(vars)};"
            vars.append(name)
            return [line]
        writable = [v for v in vars if v[0] in "vp"]  # loop counters are never written
        if r < 0.47 and not writable:
            r = 0.5
        if r < 0.40:
            v = self.r.choice(writable)
            op = self.r.choice(["=", "+=", "-=", "*=", "^=", "|=", "&="])
            return [f"{ind}{v} {op} {self.expr(vars)};"]
        if r < 0.47:
            v = self.r.choice(writable)
            return [f"{ind}{v}{self.r.choice(['++', '--'])};"]
        if r < 0.55 and self.funcs and writable:
            # Calls appear only as whole statements: C leaves the order in
            # which operands and arguments are evaluated unspecified, and
            # called functions print.
            name, arity = self.r.choice(self.funcs)
            args = ", ".join(self.expr(vars) for _ in range(arity))
            return [f"{ind}{self.r.choice(writable)} = {name}({args});"]
        if r < 0.60:
            return [f"{ind}print({self.expr(vars)});"]
        if r < 0.75 and depth < 3:
            out = [f"{ind}if ({self.expr(vars)}) {{"] + self.block(vars, depth + 1, 3)
            if self.r.random() < 0.5:
                out += [f"{ind}}} else {{"] + self.block(vars, depth + 1, 3)
            return out + [f"{ind}}}"]
        if r < 0.90 and depth < 2:
            self.loop_id += 1
            i = f"i{self.loop_id}"
            n = self.r.randint(1, 5)
            body = self.block(vars + [i], depth + 1, 4)
            if self.r.random() < 0.3:
                body.insert(self.r.randint(0, len(body)),
                            f"{ind}  if ({self.expr(vars + [i])}) {self.r.choice(['break', 'continue'])};")
            return [f"{ind}for (int {i} = 0; {i} < {n}; {i}++) {{"] + body + [f"{ind}}}"]
        if depth < 2:
            self.loop_id += 1
            c = f"w{self.loop_id}"
            body = self.block(vars + [c], depth + 1, 3)
            return ([f"{ind}int {c} = {self.r.randint(1, 5)};", f"{ind}while ({c} > 0) {{"] + body +
                    [f"{ind}  {c} = {c} - 1;", f"{ind}}}"])
        return [f"{ind}print({self.expr(vars)});"]

    def function(self, name, arity):
        params = [f"p{k}" for k in range(arity)]
        body = self.block(params, 0, 5)
        lines = [f"int {name}({', '.join('int ' + p for p in params)}) {{"] + body
        lines.append(f"  return {self.expr(params)};")
        lines.append("}")
        return lines

    def program(self):
        out = []
        for k in range(self.r.randint(0, 3)):
            name = f"f{k}"
            arity = self.r.randint(0, 4)
            out += self.function(name, arity)
            self.funcs.append((name, arity))
        body = self.block([], 0, 8)
        out += ["int main() {"] + body + ["  return 0;", "}"]
        return "\n".join(out) + "\n"


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, timeout=20, **kw)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--minicc", required=True)
    ap.add_argument("--count", type=int, default=100)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--keep", help="directory to save failing programs")
    args = ap.parse_args()
    minicc = os.path.abspath(args.minicc)

    tmp = tempfile.mkdtemp(prefix="minicc-fuzz-")
    failures = 0
    skipped = 0
    try:
        for n in range(args.count):
            src = Gen(random.Random(args.seed * 100003 + n)).program()
            path = os.path.join(tmp, "p.c")
            with open(path, "w") as f:
                f.write(src)
            with open(os.path.join(tmp, "ref.c"), "w") as f:
                f.write(PRELUDE + src)
            ref = run(["cc", "-w", "-O0", "-fwrapv", "-o", os.path.join(tmp, "ref"), os.path.join(tmp, "ref.c")])
            if ref.returncode != 0:
                print(f"program {n}: reference compiler rejected it:\n{ref.stderr}")
                failures += 1
                continue
            try:
                expected = run([os.path.join(tmp, "ref")]).stdout
            except subprocess.TimeoutExpired:
                print(f"program {n}: reference run timed out (skipped)")
                skipped += 1
                continue
            for level in ("-O0", "-O1"):
                exe = os.path.join(tmp, "m" + level)
                c = run([minicc, level, path, "-o", exe])
                try:
                    got = c.stderr if c.returncode != 0 else run([exe]).stdout
                except subprocess.TimeoutExpired:
                    got = "<timeout>"
                if got != expected:
                    failures += 1
                    print(f"program {n} ({level}): output differs from gcc")
                    if args.keep:
                        os.makedirs(args.keep, exist_ok=True)
                        shutil.copy(path, os.path.join(args.keep, f"fail_{n}.c"))
                    break
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print(f"{args.count - skipped} random programs checked at -O0 and -O1 against gcc, "
          f"{failures} mismatches ({skipped} skipped: too slow)")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
