# Day 01: Why `-O0` is ~7× slower than `-O2` (and how Clang "ran" a billion iterations in 2 ms)

## The experiment

The same loop, built three ways: GCC without optimization, GCC with `-O2`, and Clang with `-O2`.

```cpp
// bench/o_levels.cpp
#include <cstdint>
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
  // n comes from the command line, so the compiler can't precompute the result
  const uint64_t n = argc > 1
    ? std::strtoull(argv[1], nullptr, 10)
    : 1'000'000'000;
  uint64_t sum = 0;
  for (uint64_t i = 0; i < n; ++i) sum += i;
  // print the result, so the compiler can't delete the loop as dead code
  std::printf("%llu\n", static_cast<unsigned long long>(sum));
}
```

```bash
g++     -std=c++20 -O0 bench/o_levels.cpp -o build/o0
g++     -std=c++20 -O2 bench/o_levels.cpp -o build/o2
clang++ -std=c++20 -O2 bench/o_levels.cpp -o build/o2c
time ./build/o0  1000000000
time ./build/o2  1000000000
time ./build/o2c 1000000000
```

## Results

| Binary | Compiler + flags | `real` time | ns / iteration | ≈ cycles / iteration* |
|--------|------------------|-------------|----------------|-----------------------|
| `o0`   | g++ `-O0`        | 1.625 s     | 1.625          | ~7                    |
| `o2`   | g++ `-O2`        | 0.223 s     | 0.223          | ~1                    |
| `o2c`  | clang++ `-O2`    | 0.002 s     | n/a            | n/a (loop removed)    |

All three print the same result: `499999999500000000`.

\* Assuming a ~4.5 GHz boost clock. The clock speed wasn't measured, so treat the cycle counts as estimates.

**Environment**
- Laptop: Lenovo V15 G4 IRU, native Ubuntu
- CPU: `<fill in: lscpu | grep "Model name">`
- Compilers: `<fill in: g++ --version, clang++ --version>`
- Each binary was run once with `time`. These are single runs; a proper benchmark harness comes on Day 02.

## What `-O0` means

`-O` stands for *optimization level*, so `-O0` means level zero: no optimization. The compiler translates every line literally and gives every local variable a fixed address on the stack. That's what makes `-O0` good for debugging, because a debugger can show you `i` and `sum` at any line. It was never meant to be fast.

| Flag  | Meaning                          |
|-------|----------------------------------|
| `-O0` | no optimization (the default)    |
| `-O1` | basic optimizations              |
| `-O2` | full optimization (most common)  |
| `-O3` | more aggressive (extra unrolling and vectorization) |

## Why `-O0` is slow

This is the loop GCC generates at `-O0` (Intel syntax):

```asm
.L5:                               ; loop body
  mov  rax, QWORD PTR [rbp-16]     ; load i
  add  QWORD PTR [rbp-24], rax     ; load sum, add i, store sum
  add  QWORD PTR [rbp-16], 1       ; load i, add 1, store i
.L4:                               ; loop condition
  mov  rax, QWORD PTR [rbp-16]     ; load i (again)
  cmp  rax, QWORD PTR [rbp-8]      ; load n, compare i < n
  jb   .L5                         ; jump back while i < n
```

`i`, `sum` and `n` live on the stack (`[rbp-16]`, `[rbp-24]`, `[rbp-8]`), not in registers. Each iteration does **5 loads and 2 stores**.

The extra instructions are not the main problem. A modern out-of-order CPU can run several instructions in parallel. The real problem is the **loop-carried dependency through memory**: iteration *k* writes the new `i` to memory, and iteration *k+1* needs that value right away. A store followed immediately by a load from the same address goes through *store-to-load forwarding*, which costs roughly 4–5 cycles on modern x86 cores. No iteration can start its work before the previous one's store becomes readable, so the iterations form a chain:

```
-O0:
iter 1: [load i][+1][store i]
                      └── wait ~5 cycles ──┐
iter 2:                       [load i][+1][store i]
                                            └── wait ~5 cycles ──┐
iter 3:                                             [load i] ...

-O2:
iter 1: [+1]
iter 2:  [+1]
iter 3:   [+1]      ← about one iteration per cycle
```

About 5 cycles of waiting per iteration, plus the add itself and some loop overhead, matches the ~7 cycles per iteration that was measured.

### "Memory" here does not mean RAM

The variables have RAM addresses, but the hardware never goes out to DRAM for them. Hot data is served from the store buffer and the L1 cache, right next to the core:

| Level     | Latency (approx.) |
|-----------|-------------------|
| Register  | ~0.2 ns (1 cycle) |
| L1 cache  | ~1 ns             |
| L2 cache  | ~3–5 ns           |
| L3 cache  | ~10–20 ns         |
| DRAM      | ~80–100 ns        |

The measurement itself confirms this. If every iteration went to DRAM, it would take at least ~100 ns. The measured time was 1.6 ns.

## Why `-O2` is fast

This is GCC's `-O2` loop:

```asm
.L4:
  lea  rdx, [rdx+rcx*2+1]   ; sum += i + (i+1)   (two iterations at once)
  add  rcx, 2               ; i += 2
  cmp  rax, rcx
  jne  .L4
```

- **Register allocation:** `i` (`rcx`), `sum` (`rdx`) and `n` (`rax`) stay in registers for the whole loop. There are no loads or stores at all.
- **Loop unrolling:** GCC handles two iterations per pass (`i + (i+1) = 2i + 1`).
- The dependency chain is now register → register, so the cost is about 1 cycle per original iteration. Compared with `-O0`, that's the ~7× difference.

## Why Clang finished in 2 ms

Clang's `-O2` output has **no loop at all**. Both of its jumps go forward, and a loop needs a jump backward. In place of the loop there are six instructions:

```asm
lea  rax, [rcx - 1]      ; rcx = n  →  rax = n - 1
lea  rdx, [rcx - 2]      ;             rdx = n - 2
mul  rdx                 ; (n-1)(n-2), as a 128-bit product
shld rdx, rax, 63        ; divide the 128-bit product by 2
lea  rbx, [rcx + rdx]    ; + n
dec  rbx                 ; - 1
```

Clang recognized that the loop computes `0 + 1 + … + (n-1)` and replaced it with the closed form (Gauss's formula):

```
(n-1)(n-2)/2 + (n-1)  =  n(n-1)/2
n = 10^9  →  999,999,999 · 10^9 / 2  =  499,999,999,500,000,000
```

One billion additions became one multiplication and one shift. C++ allows this under the **as-if rule**: the compiler may transform code in any way, as long as the observable behavior (here, the printed sum) stays the same. The 2 ms is just process startup and `printf`. GCC doesn't recognize this pattern here, so it ran the real loop.

**Benchmarking lesson:** the goal was to measure a loop, and Clang removed the loop. A benchmark can end up measuring nothing unless you make sure the compiler can't delete or shortcut the work.

## Side note: what `#include` costs

`#include` is a recursive copy-paste. Line counts of the preprocessed `main.cpp` from the warm-up exercise, measured with `g++ -std=c++20 -E main.cpp | wc -l`:

| What `main.cpp` pulled in              | Preprocessed lines |
|----------------------------------------|--------------------|
| `<iostream>` + `<string>` (directly)   | 43,181             |
| `<string>` (via `greet.h`)             | 31,825             |
| `<string_view>` (via `greet.h`)        | 18,789             |

The source file itself is about 5 lines; everything else comes from headers. This affects **compile time**, not runtime speed. Keep heavy includes in `.cpp` files and give headers only what their declarations need.

## Takeaways

1. **Never benchmark at `-O0`.** Use `-O2`, `-O3` or `RelWithDebInfo`.
2. **At `-O0`, variables live in memory; at `-O2`, they live in registers.** The real cost is the store → load dependency chain between iterations, not the extra instructions.
3. **A loop can't run faster than its longest dependency chain** from one iteration to the next.
4. **The compiler may transform or delete the code you're measuring** (as-if rule). Use the result, and check the assembly (Compiler Explorer, or `objdump -d`).
