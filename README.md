# L-ASM (Loom Assembly) v1.1

[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-blue)](LICENSE)
[![Platform: Windows x64](https://img.shields.io/badge/platform-Windows%20x64-lightgrey)]()
[![Self-hosted: yes](https://img.shields.io/badge/self--hosted-yes-brightgreen)]()
[![Version: 1.1](https://img.shields.io/badge/version-1.1-orange)]()

Self-hosted x86-64 assembler for Windows, written in itself. **No limits.**

L-ASM is a small, educational x86-64 assembler with Intel-like syntax. It targets Windows PE32+ (COFF AMD64) and is completely self-hosted: the assembler itself is written in L-ASM and compiles itself byte-for-byte.

Part of the Loom ecosystem. Linux/ELF64 support is planned.

---

## Table of Contents

- [What's New in v1.1](#whats-new-in-v11)
  - [1. No More Built-in Limits](#1-no-more-built-in-limits)
  - [2. New Instructions](#2-new-instructions)
  - [3. Bug Fixes](#3-bug-fixes)
- [Quick Start](#quick-start)
- [Installation](#installation)
- [Usage](#usage)
- [Hello, World](#hello-world)
- [Instruction Set (v1.1)](#instruction-set-v11)
- [Registers](#registers)
- [Size Prefixes](#size-prefixes)
- [Addressing Modes](#addressing-modes)
- [Data Directives](#data-directives)
- [Examples](#examples)
- [Contributing & Testing](#contributing--testing)
- [License](#license)

---

## What's New in v1.1

### 1. No More Built-in Limits

| Limit | v1.0 | v1.1 |
| :--- | :--- | :--- |
| Section size | 4 MB (`MAX_SECT_SIZE`) | Unlimited (dynamic buffer, `realloc`) |
| Symbol count | 16,384 | Unlimited |
| Relocation count | 32,768 | Unlimited |
| Label/name length | 127 bytes | Unlimited (`char *` + `strdup`) |
| String literal length | Limited by section | Unlimited |
| COFF string table | 512 KB fixed | Dynamic growth |
| Input files (`llink`) | 256 | Unlimited |
| `-L` paths | 32 | Unlimited |
| `-l` libs | 64 | Unlimited |
| DLL count (`llink`) | 64 / `MAX_DLLS` 1024 | Unlimited |

> **Note:** The COFF/PE format itself is 32-bit (file offsets, `NumberOfSections = uint16_t`, `NumberOfSymbols = uint32_t`). The parser has no limits; the format physically cannot represent > 4 GB or > 65,535 sections. That is a format constraint, not a tool constraint.

### 2. New Instructions

| Mnemonic | Forms | Opcode |
| :--- | :--- | :--- |
| `lock` (prefix) | `lock <instr>` | `F0` |
| `xchg` | `reg, reg` / `reg, mem` / `mem, reg` | `86/87 /r` |
| `bt` | `reg, reg` / `mem, reg` / `reg, imm8` / `mem, imm8` | `0F A3 /r`, `0F BA /4 ib` |
| `setcc` | `reg8` / `mem8` | `0F 90+cc /0` |
| `cmovcc` | `reg, reg` / `reg, mem` | `0F 40+cc /r` |

Supported `cc` variants: `e`/`z`, `ne`/`nz`, `b`/`c`/`nae`, `ae`/`nb`/`nc`, `be`/`na`, `a`/`nbe`, `l`/`nge`, `ge`/`nl`, `le`/`ng`, `g`/`nle`.

### 3. Bug Fixes

- **`REL32_1/2/4` for ALU `[mem], imm`:** `cmp dword [g_value], 99` now patches correctly.
- **`[symbol + disp]`:** RIP-relative addressing with addend (e.g., `lea r1, [g_arr + 8]`, `mov r0, [g_value + 4]`).
- **Windows x64 ABI in `main`:** `printf`/`ExitProcess` arguments are passed in `RCX`/`RDX`/`R8`/`R9` (`r1`/`r2`/`r3`/`r4`), not `RAX`.
- **`dword`/`qword` prefixes:** Explicit size specifiers for memory operands. Without a prefix, `[...]` defaults to 8 bytes.

---

## Quick Start

```bat
lasm hello.lasm -o hello.exe
hello.exe
```

`lasm` is a driver that invokes `lasm1_1` (assembler) and `llink` (linker) automatically — similar to how `gcc` orchestrates C compilation.

---

## Installation

### From MSI (Recommended)
1. Download `l-asm-1.1.msi` from the [Releases](../../releases) page.
2. Run the installer.
3. Open a new terminal window and verify installation:
   ```bat
   lasm --help
   ```

### From Source
Requires **MSVC** or **MinGW-w64** for the C components, plus a prebuilt `lasm1_1.exe` from Releases for bootstrapping. Building from source produces:
- `lasm.exe` — driver
- `llink.exe` — PE32+ linker
- `lasm1_0.exe` — self-hosted assembler
- `lasm1_1.exe` — assembler

---

## Usage

```text
lasm [options] file.lasm [file2.lasm ...] [-o out.exe]

Options:
  -c                 Compile only (produce .obj)
  -o <path>          Output file path
  -L<dir>            Add library search directory
  -l<lib>            Link against library name
  --subsystem <s>    Target subsystem: console (default) or windows
  -v                 Enable verbose output
```

---

## Hello, World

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

    lea r1, [msg]          ; arg1 = RCX = format string
    mov r2, 45             ; arg2 = RDX = 45
    call printf

    mov r10, 32
    add sp, r10
    mov r0, 0
    pop bp
    ret
```

**Output:**
```text
Hello from L-ASM! Result = 45
```

---

## Instruction Set (v1.1)

| Category | Mnemonics |
| :--- | :--- |
| **No-op / Return** | `nop` (`90`), `ret` (`C3`) |
| **Stack** | `push` reg/imm, `pop` reg |
| **Data Movement** | `mov`, `movsx`, `movzx`, `lea` |
| **ALU** | `add`, `or`, `and`, `sub`, `xor`, `cmp`, `test` |
| **Multiply / Divide** | `imul`, `idiv`, `div` |
| **Unary** | `neg`, `not`, `inc`, `dec` |
| **Shifts** | `shl`, `shr`, `sar` (`imm8` or `r1`/`cl`) |
| **Control Flow** | `call`, `jmp`, `jcc` |
| **SSE2 (`f64`)** | `movsd`, `addsd`, `subsd`, `mulsd`, `divsd`, `ucomisd`, `cvtsi2sd`, `cvttsd2si` |
| **New in v1.1** | `lock`, `xchg`, `bt`, `setcc`, `cmovcc` |

---

## Registers

### General-Purpose Registers

| L-ASM | x86-64 | Windows x64 ABI Role |
| :--- | :--- | :--- |
| `r0` | `RAX` | Return value |
| `r1` | `RCX` | Argument 1 |
| `r2` | `RDX` | Argument 2 |
| `r3` | `R8` | Argument 3 |
| `r4` | `R9` | Argument 4 |
| `r5` | `R10` | Scratch (volatile) |
| `r6` | `R11` | Scratch (volatile) |
| `r7` | `RDI` | Callee-saved |
| `r8` | `RSI` | Callee-saved |
| `r9` | `RBX` | Callee-saved |
| `r10` | `R12` | Callee-saved |
| `r11` | `R13` | Callee-saved |
| `r12` | `R14` | Callee-saved |
| `r13` | `R15` | Callee-saved |
| `bp` | `RBP` | Frame pointer |
| `sp` | `RSP` | Stack pointer |

### Floating-Point Registers
- `f0`–`f15` map directly to `XMM0`–`XMM15`.

> **Important:** `r1 = RCX`, `r2 = RDX`, `r3 = R8`, `r4 = R9` follow the Windows x64 calling convention for the first four integer arguments.

---

## Size Prefixes

L-ASM does not have 32-bit or 8-bit register names (`eax`, `al`, etc.) — all `rN` registers are 64-bit. Use explicit size prefixes when accessing memory operands:

```asm
mov r0, byte  [g_byte]     ; 8-bit
mov r0, word  [g_word]     ; 16-bit
mov r0, dword [g_value]    ; 32-bit (zero-extended)
mov r0, qword [g_arr]      ; 64-bit
```

For `mov [mem], reg`, the operand size is determined by the prefix. Without a prefix, `[...]` defaults to **8 bytes** (`qword`).

---

## Addressing Modes

L-ASM supports the following addressing modes:

- **Register:** `r0`
- **Immediate:** `42`
- **RIP-relative symbol:** `[g_value]`
- **RIP-relative with addend (v1.1):** `[g_arr + 8]`
- **Register indirect:** `[r0]`
- **Base + displacement:** `[r0 + 8]`
- **Base + scaled index:** `[r0 + r1*4]`
- **Base + scaled index + displacement:** `[r0 + r1*8 + 32]`
- **Direct memory address:** `[0x1000]`

---

## Data Directives

| Directive | Size | Example |
| :--- | :--- | :--- |
| `db` | 1 byte | `db "hello", 0` |
| `dw` | 2 bytes | `dw 0x1234` |
| `dd` | 4 bytes | `dd 42` |
| `dq` | 8 bytes | `dq 0x1122334455667788` |
| `resb` / `resw` / `resd` / `resq` | Reserve `1 / 2 / 4 / 8 × N` bytes | `resq 16` (`.bss` only) |

String literals in `db "..."` support standard escape sequences: `\n`, `\r`, `\t`, `\0`, `\\`, `\"`.

---

## Examples

### `lock`, `xchg`, `bt`, `setcc`, and `cmovcc`

```asm
mov r0, 42
lock xchg r0, dword [g_val]

mov r0, 0x10
mov r1, 4
bt r0, r1
jb .bit_set

mov r0, 1
mov r1, 2
cmp r0, r1
setl byte [g_flag]

mov r2, 100
mov r3, 200
cmovl r2, r3
```

### RIP-Relative Addressing with Addend

```asm
lea r0, [g_arr + 16]
mov r1, qword [g_arr + 24]
```

### `dword` and `qword` Memory Prefixes

```asm
mov r0, dword [g_dword]
cmp dword [g_dword], 42

mov r0, qword [g_qword]
add qword [g_qword], r0
```

---

## Contributing & Testing

This is a one-person educational project. Issues and pull requests are welcome, though response times may vary.

To run the test suite, assemble and execute `mega_test.lasm`:
```bat
lasm mega_test.lasm -o mega_test.exe
mega_test.exe
```
Expected output:
```text
MEGA_TEST: OK
```

---

## License

This project is licensed under the **GNU General Public License v3.0**. See the [LICENSE](LICENSE) file for details.
