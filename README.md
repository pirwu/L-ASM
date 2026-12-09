# L-ASM (Loom Assembly)

> A self-hosted x86-64 assembler for Windows, written in itself.

![License](https://img.shields.io/badge/license-GPL--3.0-blue)
![Platform](https://img.shields.io/badge/platform-Windows%20x64-lightgrey)
![Self-hosted](https://img.shields.io/badge/self--hosted-yes-brightgreen)
![Version](https://img.shields.io/badge/version-1.0-orange)

L-ASM is a small, educational x86-64 assembler with an Intel-like syntax.
It targets **Windows PE32+** (COFF AMD64) and is **self-hosted**: the
assembler itself is written in L-ASM and compiles itself byte-for-byte.

Part of the **Loom** ecosystem. Linux/ELF64 support is planned.

---

## Features

- Intel-like syntax, easy to read: `mov r1, r2`, `[r7 + r8*8]`
- Self-hosted compiler (`lasm1_0.exe` is built by L-ASM itself)
- Two-pass assembler with relocations (`ADDR64`, `REL32..REL32_5`, `ADDR32NB`)
- Sections: `.code` / `.text`, `.data`, `.rodata`, `.bss`
- Data directives: `db`, `dw`, `dd`, `dq`, `resb`, `resw`, `resd`, `resq`
- ~50 instructions: integer ALU, shifts, branches, `imul`/`idiv`/`div`,
  `movsx`/`movzx`, `lea`, `call`/`jmp`/`jcc`, and a small SSE2 subset
  (`movsd`, `addsd`, `subsd`, `mulsd`, `divsd`, `ucomisd`, `cvtsi2sd`, `cvttsd2si`)
- COFF object output, PE32+ executable output via `llink`
- Import resolution for `msvcrt.dll` and `kernel32.dll`
- SIB addressing: `[base + index*scale + disp]`
- RIP-relative addressing for labels: `[label]`
- Modules: `extern` / `global`

---

## Quick start

```bat
:: assemble
lasm hello.lasm -o hello.exe

:: run
hello.exe
```

`lasm` is a driver that runs `lasm1_0` (the assembler) and `llink` (the linker)
for you — like `gcc` does for C.

## Installation

### From MSI (recommended)

1. Download `l-asm-1.0.msi` from Releases.
2. Run the installer. It puts `lasm.exe`, `lasm1_0.exe`, and `llink.exe`
   into `%ProgramFiles%\L-ASM\` and adds that folder to `PATH`.
3. Open a new terminal and run `lasm --help`.

### From source

Requirements: MSVC (or MinGW-w64) for the C parts, plus a prebuilt
`lasm1_0.exe` from Releases for bootstrapping.

This builds:

- `lasm.exe` — command-line driver (C)
- `llink.exe` — linker (C)
- `lasm1_0.exe` — assembler (self-hosted, built from `src/*.lasm`)

## Usage

```text
lasm [options] file.lasm [file2.lasm ...] [-o out.exe]

  -c                 Compile only (produce .obj)
  -o <path>          Output file
  -L<dir>            Library search directory (passed to llink)
  -l<lib>            Library name (passed to llink)
  --subsystem <s>    console (default) or windows
  -v                 Verbose: print each tool invocation
```

### Examples

```bat
:: single file -> exe
lasm hello.lasm -o hello.exe

:: multiple modules
lasm main.lasm symbols.lasm -o app.exe

:: compile only
lasm -c main.lasm -o main.obj

:: link manually
lasm1_0 main.lasm -o main.obj
llink main.obj -o app.exe
```

## Hello, world

`hello.lasm`:

```asm
extern printf

.data
    msg: db "Hello from L-ASM! Result = %d", 10, 0

.code
main:
    push bp
    mov bp, sp
    mov r10, 32
    sub sp, r10

    lea r1, msg
    mov r2, 45
    call printf

    mov r10, 32
    add sp, r10
    mov r0, 0
    pop bp
    ret
```

```bat
lasm hello.lasm -o hello.exe
hello.exe
```

Output:

```text
Hello from L-ASM! Result = 45
```

## How self-hosting works

`lasm1_0.exe` is produced by L-ASM from the sources in `src/`.
The bootstrap chain is:

1. Download a prebuilt `lasm1_0.exe` from Releases (bootstrap binary).
2. Build the next generation:

   ```bat
   lasm1_0 src\main.lasm src\symbols.lasm src\parser.lasm src\encoder.lasm src\operand.lasm -o lasm_gen2.obj
   llink lasm_gen2.obj -o lasm_gen2.exe
   ```

3. Compare:

   ```bat
   fc /b lasm1_0.exe lasm_gen2.exe
   ```

4. If the files are identical, the fixed point is reached.

## Project structure

```text
l-asm/
├── src/            # assembler sources (written in L-ASM)
├── test/           # mega_test.lasm, hello.lasm, ...
├── README.md
├── TUTORIAL.md
└── LICENSE         # GPL-3.0
```

## Instruction set (summary)

| Group | Mnemonics |
|-------|-----------|
| No-op / return | `nop`, `ret` |
| Stack | `push`, `pop` |
| Move | `mov`, `movsx`, `movzx`, `lea` |
| ALU | `add`, `or`, `and`, `sub`, `xor`, `cmp`, `test` |
| Multiply / divide | `imul`, `idiv`, `div` |
| Unary | `neg`, `not`, `inc`, `dec` |
| Shifts | `shl`, `shr`, `sar` |
| Control flow | `call`, `jmp`, `je`, `jz`, `jne`, `jnz`, `jb`, `jae`, `jbe`, `ja`, `jl`, `jge`, `jle`, `jg` |
| SSE2 (f64) | `movsd`, `addsd`, `subsd`, `mulsd`, `divsd`, `ucomisd`, `cvtsi2sd`, `cvttsd2si` |

## Registers

| L-ASM | x86-64 | Notes |
|-------|--------|-------|
| r0 | rax | return value, scratch |
| r1 | rcx | arg0 / scratch |
| r2 | rdx | arg1 / scratch |
| r3 | r8 | arg2 / scratch |
| r4 | r9 | arg3 / scratch |
| r5–r6 | r10–r11 | scratch |
| r7–r12 | rdi, rsi, rbx, r12–r15 | registers |
| bp | rbp | frame pointer |
| sp | rsp | stack pointer |
| f0–f6 | xmm0–xmm6 | float registers |

## Limitations

- Windows x64 only (PE32+ / COFF AMD64). Linux/ELF64 is planned.
- No macros, no include. Modules via `extern`/`global`.
- No debug info (`.debug` sections are ignored by `llink`).
- No `.pdata`/`.xdata` (SEH/unwind) — `llink` drops them.
- Max section size: 4 MB. Max symbols: 16384. Max relocations: 32768.
- Max imports: 2048. Max DLLs: 64.
- Variadic calls to `printf` with `%f` need a workaround:
  pass the f64 value both in `f1` and in `r2` (see `mega_test.lasm`, step 6).

## Roadmap

- [ ] Linux / ELF64
- [ ] Macros (`%macro`, `%endmacro`)
- [ ] `include`
- [ ] Debug info (CodeView / DWARF)
- [ ] Short jumps and `imm8`/`imm32` optimization
- [ ] More instructions: `cmov`, `setcc`, `xchg`, `adc`, `sbb`
- [ ] Full Win64 ABI compliance (variadic `al` handling)
- [ ] Loom toolchain integration (`loom build`)

## Contributing

This is a one-person educational project. Issues and PRs are welcome,
but response time may be slow.

Tests: run `test\mega_test.lasm` and check for `ALL 7 SUBSYSTEMS PASSED`.

## License

GNU General Public License v3.0. See [LICENSE](LICENSE).

my telegram: @pirwui
