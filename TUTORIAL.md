# L-ASM Tutorial

A hands-on introduction to L-ASM. By the end you will write functions,
loops, modules, and call into Windows APIs.

> Audience: you know at least one programming language. No prior assembly needed.

---

## 1. What is an assembler?

An assembler turns text like `mov r1, 42` into machine code bytes.
L-ASM does this in two passes:

1. **Pass 1** — scan the source, record labels and their offsets.
2. **Pass 2** — emit bytes, resolve labels, emit relocations.

Then `llink` combines `.obj` files into a `.exe`.

---

## 2. Registers

L-ASM exposes 13 general-purpose registers and 7 floating-point registers.

| L-ASM | Role |
|---|---|
| `r0`  | return value, scratch |
| `r1`–`r4` | arguments 0–3 (Win64 order), scratch |
| `r5`–`r6` | scratch |
| `r7`–`r12` | callee-saved |
| `bp`  | frame pointer |
| `sp`  | stack pointer |
| `f0`–`f6` | SSE2 floating point |

---

## 3. Your first program

```asm
.code
main:
    mov r0, 42
    ret
```

Assemble:

```bat
lasm first.lasm -o first.exe
```

Nothing visible happens — the program just returns 42. To print, we need
`printf` from `msvcrt.dll`.

## 4. Calling external functions

```asm
extern printf

.data
    msg: db "Hello, %d", 10, 0

.code
main:
    push bp
    mov bp, sp
    mov r10, 32
    sub sp, r10          ; shadow space + alignment

    lea r1, msg
    mov r2, 7
    call printf

    mov r10, 32
    add sp, r10
    mov r0, 0
    pop bp
    ret
```

Key points:

- `r1`, `r2`, ... map to Win64 argument registers `rcx`, `rdx`, ...
- Reserve 32 bytes of shadow space before calling Win64 functions.
- Keep the stack 16-byte aligned at the call.

## 5. Arithmetic

```asm
mov r0, 10
add r0, 5       ; r0 = 15
sub r0, 3       ; r0 = 12
imul r0, 2      ; r0 = 24
mov r1, 4
idiv r1         ; r0 = 6, r2 = 0 (remainder in r2)
```

`idiv` and `div` use `r0` (quotient) and `r2` (remainder).

## 6. Branches and loops

```asm
mov r0, 0
mov r1, 10
.loop:
    add r0, r1
    dec r1
    cmp r1, 0
    jg .loop
; r0 = 55
```

Local labels start with `.` and are scoped to the nearest global label.

## 7. Memory and SIB addressing

```asm
.data
    arr: dq 10, 20, 30, 40, 50

.code
    lea r7, arr
    mov r8, 2
    mov r0, qword [r7 + r8*8]   ; r0 = 30
```

Forms:

- `[reg]`
- `[reg + disp]`
- `[reg + reg*scale + disp]` — scale 1, 2, 4, or 8
- `[label]` — RIP-relative

`sp` cannot be used as an index register.

## 8. Functions and the stack

```asm
sum:
    ; r1, r2 -> r0
    mov r0, r1
    add r0, r2
    ret

main:
    push bp
    mov bp, sp
    mov r10, 32
    sub sp, r10

    mov r1, 3
    mov r2, 4
    call sum            ; r0 = 7

    mov r10, 32
    add sp, r10
    pop bp
    ret
```

If a function uses `r7`–`r12` or `bp`, it must save and restore them.

## 9. Data sections

```asm
.data
    counter: dd 0
    name:    db "Loom", 0

.rodata
    pi:      dq 4614256656552045848   ; 3.14159... as IEEE-754

.bss
    buffer:  resb 256
```

- `.data` — initialized, writable
- `.rodata` — initialized, read-only (mapped to `.rdata` in PE)
- `.bss` — zero-initialized, no file data

## 10. Modules: extern and global

`math.lasm`:

```asm
global add_two
.code
add_two:
    mov r0, r1
    add r0, r2
    ret
```

`main.lasm`:

```asm
extern add_two
extern printf

.rodata
    fmt: db "result = %d", 10, 0

.code
main:
    push bp
    mov bp, sp
    mov r10, 32
    sub sp, r10

    mov r1, 20
    mov r2, 22
    call add_two
    mov r2, r0
    lea r1, fmt
    call printf

    mov r10, 32
    add sp, r10
    mov r0, 0
    pop bp
    ret
```

```bat
lasm main.lasm math.lasm -o app.exe
```

## 11. Floating point (SSE2)

```asm
.rodata
    two: dq 4611686018427387904   ; 2.0

.code
    movsd f0, qword [two]
    mulsd f0, f0                  ; 4.0
    cvtsi2sd f1, r1               ; int -> double
    ucomisd f0, f1                ; compare
    jbe .less_or_equal
    ; ... equal or greater path ...
    jmp .done
.less_or_equal:
    ; ... less path ...
.done:
```

Supported: `movsd`, `addsd`, `subsd`, `mulsd`, `divsd`, `ucomisd`,
`cvtsi2sd`, `cvttsd2si`.

Variadic `printf` with `%f` needs the value in both `f1` and `r2`.
See `test/mega_test.lasm` step 6.

## 12. Self-hosting

Once you can build a `.exe`, try building the assembler itself:

```bat
lasm1_0 src\main.lasm src\symbols.lasm src\parser.lasm src\encoder.lasm src\operand.lasm -o lasm_gen2.obj
llink lasm_gen2.obj -o lasm_gen2.exe
fc /b lasm1_0.exe lasm_gen2.exe
```

If the files match, L-ASM compiled itself correctly.

## Exercises

1. Print `Hello, world!` using `printf`.
2. Write `max(a, b)` returning the larger of `r1`, `r2`.
3. Fill an array with squares and sum it (SIB addressing).
4. Write `factorial(n)` recursively.
5. Implement a tiny vtable with three function pointers.
6. Compute the area of a circle using `movsd`/`mulsd`.
7. Split your program into two modules and link them.
