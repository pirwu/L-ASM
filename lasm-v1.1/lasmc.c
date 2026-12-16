#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <ctype.h>

#pragma pack(push, 1)
typedef struct {
    uint16_t Machine;
    uint16_t NumberOfSections;
    uint32_t TimeDateStamp;
    uint32_t PointerToSymbolTable;
    uint32_t NumberOfSymbols;
    uint16_t SizeOfOptionalHeader;
    uint16_t Characteristics;
} COFF_Header;

typedef struct {
    char     Name[8];
    uint32_t VirtualSize;
    uint32_t VirtualAddress;
    uint32_t SizeOfRawData;
    uint32_t PointerToRawData;
    uint32_t PointerToRelocations;
    uint32_t PointerToLinenumbers;
    uint16_t NumberOfRelocations;
    uint16_t NumberOfLinenumbers;
    uint32_t Characteristics;
} COFF_SectionHeader;

typedef struct {
    uint32_t VirtualAddress;
    uint32_t SymbolTableIndex;
    uint16_t Type;
} COFF_Relocation;

typedef struct {
    union {
        char ShortName[8];
        struct {
            uint32_t Zeroes;
            uint32_t Offset;
        } LongName;
    } N;
    uint32_t Value;
    int16_t  SectionNumber;
    uint16_t Type;
    uint8_t  StorageClass;
    uint8_t  NumberOfAuxSymbols;
} COFF_Symbol;
#pragma pack(pop)

#define IMAGE_FILE_MACHINE_AMD64    0x8664
#define IMAGE_REL_AMD64_ADDR64      0x0001
#define IMAGE_REL_AMD64_ADDR32NB    0x0003
#define IMAGE_REL_AMD64_REL32       0x0004
#define IMAGE_REL_AMD64_REL32_1     0x0005
#define IMAGE_REL_AMD64_REL32_2     0x0006
#define IMAGE_REL_AMD64_REL32_3     0x0007
#define IMAGE_REL_AMD64_REL32_4     0x0008
#define IMAGE_REL_AMD64_REL32_5     0x0009

enum {
    SEC_NONE   = 0,
    SEC_CODE   = 1,
    SEC_DATA   = 2,
    SEC_RODATA = 3,
    SEC_BSS    = 4
};

/* ===================== динамические строки ===================== */

typedef struct {
    char    *data;
    size_t   len;
    size_t   cap;
} Str;

void str_init(Str *s) { s->data = NULL; s->len = 0; s->cap = 0; }
void str_free(Str *s) { free(s->data); s->data = NULL; s->len = s->cap = 0; }

void str_reserve(Str *s, size_t need) {
    if (need + 1 <= s->cap) return;
    size_t nc = s->cap ? s->cap : 64;
    while (nc < need + 1) nc *= 2;
    char *p = realloc(s->data, nc);
    if (!p) { fprintf(stderr, "L-ASM Error: out of memory\n"); exit(1); }
    s->data = p;
    s->cap  = nc;
}

void str_assign(Str *s, const char *v) {
    size_t n = strlen(v);
    str_reserve(s, n);
    memcpy(s->data, v, n + 1);
    s->len = n;
}

void str_append_ch(Str *s, char c) {
    str_reserve(s, s->len + 1);
    s->data[s->len++] = c;
    s->data[s->len]   = '\0';
}

char *str_dup_cstr(const char *v) {
    size_t n = strlen(v);
    char *p = malloc(n + 1);
    if (!p) { fprintf(stderr, "L-ASM Error: out of memory\n"); exit(1); }
    memcpy(p, v, n + 1);
    return p;
}

/* ===================== динамический буфер секции ===================== */

typedef struct {
    uint8_t *data;
    uint64_t size;
    uint64_t cap;
} SectionBuf;

SectionBuf sec_code = {0}, sec_data = {0}, sec_rodata = {0};
uint64_t   bss_size = 0;

void sec_reserve(SectionBuf *sb, uint64_t need) {
    if (need <= sb->cap) return;
    uint64_t nc = sb->cap ? sb->cap : 4096;
    while (nc < need) {
        if (nc > (uint64_t)UINT64_MAX / 2) {
            fprintf(stderr, "L-ASM Error: section buffer too large\n");
            exit(1);
        }
        nc *= 2;
    }
    uint8_t *p = realloc(sb->data, (size_t)nc);
    if (!p) {
        fprintf(stderr, "L-ASM Error: out of memory growing section buffer\n");
        exit(1);
    }
    sb->data = p;
    sb->cap  = nc;
}

/* ===================== символы / релокации ===================== */

typedef struct {
    char    *name;
    int      section;
    uint64_t offset;
    bool     is_global;
    bool     is_defined;
} Symbol;

typedef struct {
    int      section;
    uint64_t offset;
    char    *sym_name;
    uint16_t type;
} Reloc;

Symbol *symbols = NULL;
size_t  sym_count = 0;
size_t  sym_cap   = 0;

Reloc  *relocs = NULL;
size_t  reloc_count = 0;
size_t  reloc_cap   = 0;

int    current_pass = 1;
int    current_sec  = SEC_CODE;
int    current_line = 0;

void fatal(const char *msg) {
    fprintf(stderr, "L-ASM Error [line %d]: %s\n", current_line, msg);
    exit(1);
}

/* сравнение имён без ограничения длины */
int find_symbol(const char *name) {
    for (size_t i = 0; i < sym_count; i++) {
        if (strcmp(symbols[i].name, name) == 0) return (int)i;
    }
    return -1;
}

int get_or_add_symbol(const char *name) {
    int idx = find_symbol(name);
    if (idx != -1) return idx;
    if (sym_count == sym_cap) {
        sym_cap = sym_cap ? sym_cap * 2 : 256;
        Symbol *p = realloc(symbols, sym_cap * sizeof(Symbol));
        if (!p) fatal("Out of memory growing symbol table");
        symbols = p;
    }
    memset(&symbols[sym_count], 0, sizeof(Symbol));
    symbols[sym_count].name = str_dup_cstr(name);
    return (int)sym_count++;
}

void define_label(const char *name, int sec, uint64_t offset) {
    int idx = get_or_add_symbol(name);
    if (current_pass == 1 && symbols[idx].is_defined) {
        fprintf(stderr, "L-ASM Error [line %d]: Duplicate label '%s'\n",
                current_line, name);
        exit(1);
    }
    symbols[idx].section = sec;
    symbols[idx].offset = offset;
    symbols[idx].is_defined = true;
}

uint64_t get_sec_offset(int sec) {
    switch (sec) {
        case SEC_CODE:   return sec_code.size;
        case SEC_DATA:   return sec_data.size;
        case SEC_RODATA: return sec_rodata.size;
        case SEC_BSS:    return bss_size;
        default:         fatal("No active section"); return 0;
    }
}

void emit_byte_to_sec(int sec, uint8_t b) {
    if (sec == SEC_BSS) { bss_size++; return; }
    SectionBuf *sb = (sec == SEC_CODE)   ? &sec_code :
                     (sec == SEC_DATA)   ? &sec_data : &sec_rodata;
    sec_reserve(sb, sb->size + 1);
    if (current_pass == 2) sb->data[sb->size] = b;
    sb->size++;
}

void emit8(uint8_t b)   { emit_byte_to_sec(SEC_CODE, b); }
void emit16(uint16_t v) { emit8(v & 0xFF); emit8((v >> 8) & 0xFF); }
void emit32(uint32_t v) { emit16(v & 0xFFFF); emit16((v >> 16) & 0xFFFF); }
void emit64(uint64_t v) { emit32(v & 0xFFFFFFFF); emit32((v >> 32) & 0xFFFFFFFF); }

void add_reloc(int sec, uint64_t offset, const char *sym_name, uint16_t type) {
    if (current_pass != 2) return;
    if (reloc_count == reloc_cap) {
        reloc_cap = reloc_cap ? reloc_cap * 2 : 1024;
        Reloc *p = realloc(relocs, reloc_cap * sizeof(Reloc));
        if (!p) fatal("Out of memory growing relocation table");
        relocs = p;
    }
    get_or_add_symbol(sym_name);
    Reloc *r = &relocs[reloc_count++];
    r->section  = sec;
    r->offset   = offset;
    r->sym_name = str_dup_cstr(sym_name);
    r->type     = type;
}

/* ===================== операнды ===================== */

enum {
    OP_NONE,
    OP_REG,
    OP_FREG,
    OP_IMM,
    OP_MEM,
    OP_LABEL
};

typedef struct {
    int     type;
    int     reg;
    int64_t imm;
    char   *label;      /* NULL если не используется */
    int     size;
    int     base;
    int     index;
    int     scale;
    int32_t disp;
    bool    rip_rel;
} Operand;

int parse_gpr(const char *s) {
    if (strcmp(s, "r0")  == 0) return 0;
    if (strcmp(s, "r1")  == 0) return 1;
    if (strcmp(s, "r2")  == 0) return 2;
    if (strcmp(s, "sp")  == 0) return 4;
    if (strcmp(s, "bp")  == 0) return 5;
    if (strcmp(s, "r3")  == 0) return 8;
    if (strcmp(s, "r4")  == 0) return 9;
    if (strcmp(s, "r5")  == 0) return 10;
    if (strcmp(s, "r6")  == 0) return 11;
    if (strcmp(s, "r7")  == 0) return 3;
    if (strcmp(s, "r8")  == 0) return 6;
    if (strcmp(s, "r9")  == 0) return 7;
    if (strcmp(s, "r10") == 0) return 12;
    if (strcmp(s, "r11") == 0) return 13;
    if (strcmp(s, "r12") == 0) return 14;
    if (strcmp(s, "r13") == 0) return 15;
    return -1;
}

int parse_freg(const char *s) {
    if (s[0] == 'f' && isdigit((unsigned char)s[1])) {
        char *end;
        long n = strtol(s + 1, &end, 10);
        if (*end == '\0' && n >= 0 && n <= 15) return (int)n;
    }
    return -1;
}

char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    if (*s == 0) return s;
    char *end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end)) *end-- = 0;
    return s;
}

bool parse_number(const char *s, int64_t *out) {
    if (!s || !*s) return false;
    if (s[0] == '\'' && s[1] != '\0') {
        if (s[1] == '\\' && s[2] != '\0' && s[3] == '\'') {
            char c = s[2];
            *out = (c == 'n') ? '\n' :
                   (c == 't') ? '\t' :
                   (c == 'r') ? '\r' :
                   (c == '0') ? '\0' : c;
            return true;
        } else if (s[2] == '\'') {
            *out = (unsigned char)s[1];
            return true;
        }
    }
    char *end;
    long long v = strtoll(s, &end, 0);
    if (*end == '\0') { *out = (int64_t)v; return true; }
    return false;
}

void operand_free(Operand *op) {
    if (op->label) { free(op->label); op->label = NULL; }
}

Operand parse_operand(char *str) {
    Operand op;
    memset(&op, 0, sizeof(op));
    op.base = -1;
    op.index = -1;
    op.scale = 1;

    str = trim(str);
    if (!*str) { op.type = OP_NONE; return op; }

    if (strncmp(str, "byte", 4) == 0 && (isspace((unsigned char)str[4]) || str[4] == '[')) {
        op.size = 1; str = trim(str + 4);
    } else if (strncmp(str, "word", 4) == 0 && (isspace((unsigned char)str[4]) || str[4] == '[')) {
        op.size = 2; str = trim(str + 4);
    } else if (strncmp(str, "dword", 5) == 0 && (isspace((unsigned char)str[5]) || str[5] == '[')) {
        op.size = 4; str = trim(str + 5);
    } else if (strncmp(str, "qword", 5) == 0 && (isspace((unsigned char)str[5]) || str[5] == '[')) {
        op.size = 8; str = trim(str + 5);
    }

    if (str[0] == '[') {
        char *rb = strchr(str, ']');
        if (!rb) fatal("Missing ']' in memory operand");
        *rb = '\0';
        char *inner = trim(str + 1);
        op.type = OP_MEM;

        int64_t test_num;
        if (parse_gpr(inner) == -1 && !strchr(inner, '*') &&
            !parse_number(inner, &test_num)) {
            char *p = inner;
            while (isspace((unsigned char)*p)) p++;
            char *sym_start = p;
            while (*p && *p != '+' && *p != '-' && !isspace((unsigned char)*p)) p++;
            size_t sym_len = (size_t)(p - sym_start);
            if (sym_len == 0) fatal("Empty symbol in memory operand");

            char *sym = malloc(sym_len + 1);
            if (!sym) fatal("Out of memory");
            memcpy(sym, sym_start, sym_len);
            sym[sym_len] = '\0';
            if (parse_gpr(sym) != -1) {
                free(sym);
            } else {
                op.rip_rel = true;
                op.label = sym;
                int sign = 1;
                while (*p) {
                    while (isspace((unsigned char)*p)) p++;
                    if (*p == '+') { sign = 1; p++; continue; }
                    if (*p == '-') { sign = -1; p++; continue; }
                    char *num_start = p;
                    while (*p && *p != '+' && *p != '-' && !isspace((unsigned char)*p)) p++;
                    size_t num_len = (size_t)(p - num_start);
                    if (num_len == 0) continue;
                    char *num = malloc(num_len + 1);
                    if (!num) fatal("Out of memory");
                    memcpy(num, num_start, num_len);
                    num[num_len] = '\0';
                    int64_t v;
                    if (!parse_number(num, &v)) {
                        free(num);
                        fatal("Only constant displacement allowed with RIP-relative symbol");
                    }
                    free(num);
                    op.disp += (int32_t)(sign * v);
                    sign = 1;
                }
                return op;
            }
        }

        char *p = inner;
        int sign = 1;
        while (*p) {
            while (isspace((unsigned char)*p)) p++;
            if (*p == '+') { sign = 1; p++; continue; }
            if (*p == '-') { sign = -1; p++; continue; }

            /* терм произвольной длины */
            size_t start = 0;
            char *term_start = p;
            while (*p && *p != '+' && *p != '-') p++;
            size_t term_len = (size_t)(p - term_start);
            char *term = malloc(term_len + 1);
            if (!term) fatal("Out of memory");
            size_t ti = 0;
            for (size_t i = 0; i < term_len; i++) {
                if (!isspace((unsigned char)term_start[i])) term[ti++] = term_start[i];
            }
            term[ti] = '\0';
            if (ti == 0) { free(term); continue; }

            char *star = strchr(term, '*');
            if (star) {
                *star = '\0';
                int r1 = parse_gpr(term);
                int r2 = parse_gpr(star + 1);
                if (r1 != -1) {
                    op.index = r1;
                    op.scale = atoi(star + 1);
                } else if (r2 != -1) {
                    op.index = r2;
                    op.scale = atoi(term);
                } else {
                    free(term);
                    fatal("Invalid scaled index in memory operand");
                }
                if (op.scale != 1 && op.scale != 2 && op.scale != 4 && op.scale != 8) {
                    free(term);
                    fatal("Scale must be 1, 2, 4, or 8");
                }
            } else {
                int r = parse_gpr(term);
                if (r != -1) {
                    if (sign == -1) { free(term); fatal("Cannot subtract register in address"); }
                    if (op.base == -1)      op.base = r;
                    else if (op.index == -1) { op.index = r; op.scale = 1; }
                    else { free(term); fatal("Too many registers in memory operand"); }
                } else {
                    int64_t val;
                    if (!parse_number(term, &val)) {
                        free(term);
                        fatal("Invalid displacement in memory operand");
                    }
                    op.disp += (int32_t)(sign * val);
                }
            }
            free(term);
            sign = 1;
        }
        return op;
    }
    int gpr = parse_gpr(str);
    if (gpr != -1) { op.type = OP_REG;  op.reg = gpr; return op; }
    int freg = parse_freg(str);
    if (freg != -1) { op.type = OP_FREG; op.reg = freg; return op; }
    int64_t imm;
    if (parse_number(str, &imm)) { op.type = OP_IMM; op.imm = imm; return op; }
    op.type = OP_LABEL;
    op.label = str_dup_cstr(str);
    return op;
}

/* ===================== кодирование ===================== */

void emit_rex(bool w, int reg, int index, int rm) {
    uint8_t rex = 0x40;
    if (w)                         rex |= 0x08;
    if (reg >= 0 && (reg & 8))     rex |= 0x04;
    if (index >= 0 && (index & 8)) rex |= 0x02;
    if (rm >= 0 && (rm & 8))       rex |= 0x01;
    if (rex != 0x40) emit8(rex);
}

void emit_rex_force(bool w, int reg, int index, int rm) {
    uint8_t rex = 0x40;
    if (w)                         rex |= 0x08;
    if (reg >= 0 && (reg & 8))     rex |= 0x04;
    if (index >= 0 && (index & 8)) rex |= 0x02;
    if (rm >= 0 && (rm & 8))       rex |= 0x01;
    emit8(rex);
}

void emit_modrm_mem(int reg_field, Operand *m) {
    int reg_low = reg_field & 7;
    if (m->rip_rel) {
        emit8((0 << 6) | (reg_low << 3) | 5);
        add_reloc(SEC_CODE, sec_code.size, m->label, IMAGE_REL_AMD64_REL32);
        emit32((uint32_t)m->disp);   /* addend = disp */
        return;
    }
    if (m->base == -1 && m->index == -1) {
        emit8((0 << 6) | (reg_low << 3) | 4);
        emit8((0 << 6) | (4 << 3) | 5);
        emit32((uint32_t)m->disp);
        return;
    }
    if (m->index == 4) fatal("SP cannot be used as index register");
    bool need_sib = (m->index != -1) || ((m->base & 7) == 4);
    int base_low = (m->base != -1) ? (m->base & 7) : 5;
    int mod = 0;
    if (m->base == -1) mod = 0;
    else if (m->disp == 0 && (m->base & 7) != 5) mod = 0;
    else if (m->disp >= -128 && m->disp <= 127) mod = 1;
    else mod = 2;

    if (!need_sib) {
        emit8((mod << 6) | (reg_low << 3) | base_low);
    } else {
        emit8((mod << 6) | (reg_low << 3) | 4);
        int ss = (m->scale == 1) ? 0 : (m->scale == 2) ? 1 : (m->scale == 4) ? 2 : 3;
        int idx_low = (m->index != -1) ? (m->index & 7) : 4;
        emit8((ss << 6) | (idx_low << 3) | base_low);
    }
    if (m->base == -1 || mod == 2) emit32((uint32_t)m->disp);
    else if (mod == 1) emit8((uint8_t)(int8_t)m->disp);
}

void emit_alu_rr(uint8_t op_mr, int dst, int src) {
    emit_rex(true, src, -1, dst);
    emit8(op_mr);
    emit8(0xC0 | ((src & 7) << 3) | (dst & 7));
}

void emit_alu_rm(uint8_t op_rm, int dst, Operand *src) {
    int sz = src->size ? src->size : 8;
    if (sz == 2) emit8(0x66);
    emit_rex(sz == 8, dst, src->index, src->rip_rel ? -1 : src->base);
    emit8((sz == 1) ? (op_rm - 1) : op_rm);
    emit_modrm_mem(dst, src);
}

void emit_alu_mr(uint8_t op_mr, Operand *dst, int src) {
    int sz = dst->size ? dst->size : 8;
    if (sz == 2) emit8(0x66);
    emit_rex(sz == 8, src, dst->index, dst->rip_rel ? -1 : dst->base);
    emit8((sz == 1) ? (op_mr - 1) : op_mr);
    emit_modrm_mem(src, dst);
}

void emit_alu_ri(uint8_t ext, int dst, int64_t imm) {
    emit_rex(true, -1, -1, dst);
    if (imm >= -128 && imm <= 127) {
        emit8(0x83);
        emit8(0xC0 | (ext << 3) | (dst & 7));
        emit8((uint8_t)(int8_t)imm);
    } else if (imm >= -2147483648LL && imm <= 2147483647LL) {
        emit8(0x81);
        emit8(0xC0 | (ext << 3) | (dst & 7));
        emit32((uint32_t)(int32_t)imm);
    } else {
        fatal("Immediate out of 32-bit signed range for ALU instruction");
    }
}

void emit_alu_mi(uint8_t ext, Operand *dst, int64_t imm) {
    int sz = dst->size ? dst->size : 8;
    if (sz == 2) emit8(0x66);
    emit_rex(sz == 8, -1, dst->index, dst->rip_rel ? -1 : dst->base);
    if (sz == 1) {
        emit8(0x80);
        emit_modrm_mem(ext, dst);
        if (dst->rip_rel && current_pass == 2 && reloc_count > 0) {
            relocs[reloc_count - 1].type = IMAGE_REL_AMD64_REL32_1;
        }
        emit8((uint8_t)imm);
    } else if (imm >= -128 && imm <= 127) {
        emit8(0x83);
        emit_modrm_mem(ext, dst);
        if (dst->rip_rel && current_pass == 2 && reloc_count > 0) {
            relocs[reloc_count - 1].type = IMAGE_REL_AMD64_REL32_1;
        }
        emit8((uint8_t)(int8_t)imm);
    } else {
        emit8(0x81);
        emit_modrm_mem(ext, dst);
        if (dst->rip_rel && current_pass == 2 && reloc_count > 0) {
            relocs[reloc_count - 1].type = (sz == 2)
                ? IMAGE_REL_AMD64_REL32_2
                : IMAGE_REL_AMD64_REL32_4;
        }
        if (sz == 2) emit16((uint16_t)imm);
        else         emit32((uint32_t)imm);
    }
}

void emit_branch(uint8_t op1, uint8_t op2, const char *label, bool is_jcc) {
    if (is_jcc) { emit8(op1); emit8(op2); }
    else         emit8(op1);
    int idx = find_symbol(label);
    if (current_pass == 2 && idx != -1 && symbols[idx].is_defined &&
        symbols[idx].section == SEC_CODE) {
        int32_t rel = (int32_t)symbols[idx].offset - (int32_t)(sec_code.size + 4);
        emit32((uint32_t)rel);
    } else {
        add_reloc(SEC_CODE, sec_code.size, label, IMAGE_REL_AMD64_REL32);
        emit32(0);
    }
}

void assemble_instruction(const char *mnem, Operand *op1, Operand *op2) {
    if (strcmp(mnem, "nop") == 0) { emit8(0x90); return; }
    if (strcmp(mnem, "ret") == 0) { emit8(0xC3); return; }

    if (strcmp(mnem, "push") == 0) {
        if (op1->type == OP_REG) {
            if (op1->reg >= 8) emit8(0x41);
            emit8(0x50 + (op1->reg & 7));
            return;
        }
        if (op1->type == OP_IMM) {
            if (op1->imm >= -128 && op1->imm <= 127) {
                emit8(0x6A); emit8((uint8_t)op1->imm);
            } else {
                emit8(0x68); emit32((uint32_t)op1->imm);
            }
            return;
        }
        fatal("Invalid operand for push");
    }

    if (strcmp(mnem, "pop") == 0) {
        if (op1->type == OP_REG) {
            if (op1->reg >= 8) emit8(0x41);
            emit8(0x58 + (op1->reg & 7));
            return;
        }
        fatal("Invalid operand for pop");
    }

    if (strcmp(mnem, "mov") == 0) {
        if (op1->type == OP_REG && op2->type == OP_REG) {
            emit_alu_rr(0x89, op1->reg, op2->reg); return;
        }
        if (op1->type == OP_REG && op2->type == OP_IMM) {
            if (op2->imm >= 0 && op2->imm <= 0xFFFFFFFFLL) {
                if (op1->reg >= 8) emit8(0x41);
                emit8(0xB8 + (op1->reg & 7));
                emit32((uint32_t)op2->imm);
            } else if (op2->imm >= -2147483648LL && op2->imm < 0) {
                emit_rex(true, -1, -1, op1->reg);
                emit8(0xC7);
                emit8(0xC0 | (op1->reg & 7));
                emit32((uint32_t)(int32_t)op2->imm);
            } else {
                emit_rex(true, -1, -1, op1->reg);
                emit8(0xB8 + (op1->reg & 7));
                emit64((uint64_t)op2->imm);
            }
            return;
        }
        if (op1->type == OP_REG && op2->type == OP_LABEL) {
            emit_rex(true, op1->reg, -1, -1);
            emit8(0x8D);
            emit8(0x05 | ((op1->reg & 7) << 3));
            add_reloc(SEC_CODE, sec_code.size, op2->label, IMAGE_REL_AMD64_REL32);
            emit32(0);
            return;
        }
        if (op1->type == OP_REG && op2->type == OP_MEM) {
            int sz = op2->size ? op2->size : 8;
            if (sz == 1) {
                emit_rex_force(false, op1->reg, op2->index, op2->rip_rel ? -1 : op2->base);
                emit8(0x0F); emit8(0xB6);
            } else if (sz == 2) {
                emit_rex(false, op1->reg, op2->index, op2->rip_rel ? -1 : op2->base);
                emit8(0x0F); emit8(0xB7);
            } else if (sz == 4) {
                emit_rex(false, op1->reg, op2->index, op2->rip_rel ? -1 : op2->base);
                emit8(0x8B);
            } else {
                emit_rex(true, op1->reg, op2->index, op2->rip_rel ? -1 : op2->base);
                emit8(0x8B);
            }
            emit_modrm_mem(op1->reg, op2);
            return;
        }
        if (op1->type == OP_MEM && op2->type == OP_REG) {
            int sz = op1->size ? op1->size : 8;
            if (sz == 2) emit8(0x66);
            if (sz == 1) {
                emit_rex_force(false, op2->reg, op1->index, op1->rip_rel ? -1 : op1->base);
                emit8(0x88);
            } else {
                emit_rex(sz == 8, op2->reg, op1->index, op1->rip_rel ? -1 : op1->base);
                emit8(0x89);
            }
            emit_modrm_mem(op2->reg, op1);
            return;
        }
        if (op1->type == OP_MEM && op2->type == OP_IMM) {
            int sz = op1->size ? op1->size : 8;
            if (sz == 2) emit8(0x66);
            emit_rex(sz == 8, -1, op1->index, op1->rip_rel ? -1 : op1->base);
            emit8((sz == 1) ? 0xC6 : 0xC7);
            emit_modrm_mem(0, op1);
            if (op1->rip_rel && current_pass == 2 && reloc_count > 0) {
                relocs[reloc_count - 1].type = (uint16_t)(IMAGE_REL_AMD64_REL32 +
                    ((sz == 1) ? 1 : (sz == 2) ? 2 : 4));
            }
            if (sz == 1) emit8((uint8_t)op2->imm);
            else if (sz == 2) emit16((uint16_t)op2->imm);
            else emit32((uint32_t)(int32_t)op2->imm);
            return;
        }
        fatal("Unsupported operand combination for mov");
    }

    if (strcmp(mnem, "movsx") == 0 || strcmp(mnem, "movzx") == 0) {
        bool is_sx = (mnem[3] == 's');
        if (op1->type != OP_REG || op2->type != OP_MEM)
            fatal("movsx/movzx require reg, byte/word/dword [mem]");
        int sz = op2->size ? op2->size : 1;
        emit_rex(true, op1->reg, op2->index, op2->rip_rel ? -1 : op2->base);
        if (sz == 1)      { emit8(0x0F); emit8(is_sx ? 0xBE : 0xB6); }
        else if (sz == 2) { emit8(0x0F); emit8(is_sx ? 0xBF : 0xB7); }
        else if (sz == 4 && is_sx) emit8(0x63);
        else fatal("Invalid memory size for movsx/movzx");
        emit_modrm_mem(op1->reg, op2);
        return;
    }

    if (strcmp(mnem, "lea") == 0) {
        if (op1->type != OP_REG) fatal("lea destination must be register");
        if (op2->type == OP_LABEL) {
            emit_rex(true, op1->reg, -1, -1);
            emit8(0x8D);
            emit8(0x05 | ((op1->reg & 7) << 3));
            add_reloc(SEC_CODE, sec_code.size, op2->label, IMAGE_REL_AMD64_REL32);
            emit32(0);
            return;
        }
        if (op2->type == OP_MEM) {
            emit_rex(true, op1->reg, op2->index, op2->rip_rel ? -1 : op2->base);
            emit8(0x8D);
            emit_modrm_mem(op1->reg, op2);
            return;
        }
        fatal("Invalid source for lea");
    }

    struct { const char *name; uint8_t mr; uint8_t rm; uint8_t ext; } alu_ops[] = {
        {"add", 0x01, 0x03, 0},
        {"or",  0x09, 0x0B, 1},
        {"and", 0x21, 0x23, 4},
        {"sub", 0x29, 0x2B, 5},
        {"xor", 0x31, 0x33, 6},
        {"cmp", 0x39, 0x3B, 7},
        {NULL, 0, 0, 0}
    };
    for (int i = 0; alu_ops[i].name != NULL; i++) {
        if (strcmp(mnem, alu_ops[i].name) == 0) {
            if (op1->type == OP_REG && op2->type == OP_REG) {
                emit_alu_rr(alu_ops[i].mr, op1->reg, op2->reg); return;
            }
            if (op1->type == OP_REG && op2->type == OP_MEM) {
                emit_alu_rm(alu_ops[i].rm, op1->reg, op2); return;
            }
            if (op1->type == OP_MEM && op2->type == OP_REG) {
                emit_alu_mr(alu_ops[i].mr, op1, op2->reg); return;
            }
            if (op1->type == OP_REG && op2->type == OP_IMM) {
                emit_alu_ri(alu_ops[i].ext, op1->reg, op2->imm); return;
            }
            if (op1->type == OP_MEM && op2->type == OP_IMM) {
                emit_alu_mi(alu_ops[i].ext, op1, op2->imm); return;
            }
            fatal("Invalid operands for ALU instruction");
        }
    }

    if (strcmp(mnem, "test") == 0) {
        if (op1->type == OP_REG && op2->type == OP_REG) {
            emit_alu_rr(0x85, op1->reg, op2->reg); return;
        }
        if (op1->type == OP_REG && op2->type == OP_IMM) {
            emit_rex(true, -1, -1, op1->reg);
            emit8(0xF7);
            emit8(0xC0 | (op1->reg & 7));
            emit32((uint32_t)(int32_t)op2->imm);
            return;
        }
        fatal("Invalid operands for test");
    }

    if (strcmp(mnem, "imul") == 0) {
        if (op1->type == OP_REG && op2->type == OP_REG) {
            emit_rex(true, op1->reg, -1, op2->reg);
            emit8(0x0F); emit8(0xAF);
            emit8(0xC0 | ((op1->reg & 7) << 3) | (op2->reg & 7));
            return;
        }
        if (op1->type == OP_REG && op2->type == OP_MEM) {
            emit_rex(true, op1->reg, op2->index, op2->rip_rel ? -1 : op2->base);
            emit8(0x0F); emit8(0xAF);
            emit_modrm_mem(op1->reg, op2);
            return;
        }
        if (op1->type == OP_REG && op2->type == OP_IMM) {
            emit_rex(true, op1->reg, -1, op1->reg);
            if (op2->imm >= -128 && op2->imm <= 127) {
                emit8(0x6B);
                emit8(0xC0 | ((op1->reg & 7) << 3) | (op1->reg & 7));
                emit8((uint8_t)op2->imm);
            } else {
                emit8(0x69);
                emit8(0xC0 | ((op1->reg & 7) << 3) | (op1->reg & 7));
                emit32((uint32_t)(int32_t)op2->imm);
            }
            return;
        }
        fatal("Invalid operands for imul");
    }

    if (strcmp(mnem, "idiv") == 0 || strcmp(mnem, "div") == 0) {
        bool is_signed = (mnem[0] == 'i');
        if (is_signed) { emit8(0x48); emit8(0x99); }
        else           { emit8(0x48); emit8(0x31); emit8(0xD2); }
        uint8_t ext = is_signed ? 7 : 6;
        if (op1->type == OP_REG) {
            emit_rex(true, -1, -1, op1->reg);
            emit8(0xF7);
            emit8(0xC0 | (ext << 3) | (op1->reg & 7));
            return;
        }
        if (op1->type == OP_MEM) {
            emit_rex(true, -1, op1->index, op1->rip_rel ? -1 : op1->base);
            emit8(0xF7);
            emit_modrm_mem(ext, op1);
            return;
        }
        fatal("Invalid operand for idiv/div");
    }

    if (strcmp(mnem, "neg") == 0 || strcmp(mnem, "not") == 0 ||
        strcmp(mnem, "inc") == 0 || strcmp(mnem, "dec") == 0) {
        uint8_t opc = (mnem[0] == 'i' || mnem[0] == 'd') ? 0xFF : 0xF7;
        uint8_t ext = (strcmp(mnem, "inc") == 0) ? 0 :
                      (strcmp(mnem, "dec") == 0) ? 1 :
                      (strcmp(mnem, "not") == 0) ? 2 : 3;
        if (op1->type == OP_REG) {
            emit_rex(true, -1, -1, op1->reg);
            emit8(opc);
            emit8(0xC0 | (ext << 3) | (op1->reg & 7));
            return;
        }
        if (op1->type == OP_MEM) {
            int sz = op1->size ? op1->size : 8;
            if (sz == 2) emit8(0x66);
            emit_rex(sz == 8, -1, op1->index, op1->rip_rel ? -1 : op1->base);
            emit8((sz == 1) ? (opc - 1) : opc);
            emit_modrm_mem(ext, op1);
            return;
        }
        fatal("Invalid operand for unary instruction");
    }

    if (strcmp(mnem, "shl") == 0 || strcmp(mnem, "shr") == 0 || strcmp(mnem, "sar") == 0) {
        uint8_t ext = (strcmp(mnem, "shl") == 0) ? 4 :
                      (strcmp(mnem, "shr") == 0) ? 5 : 7;
        if (op1->type == OP_REG && op2->type == OP_IMM) {
            emit_rex(true, -1, -1, op1->reg);
            emit8(0xC1);
            emit8(0xC0 | (ext << 3) | (op1->reg & 7));
            emit8((uint8_t)op2->imm);
            return;
        }
        if (op1->type == OP_REG && op2->type == OP_REG && op2->reg == 1) {
            emit_rex(true, -1, -1, op1->reg);
            emit8(0xD3);
            emit8(0xC0 | (ext << 3) | (op1->reg & 7));
            return;
        }
        fatal("Shifts require reg, imm8 or reg, r1");
    }

    if (strcmp(mnem, "call") == 0) {
        if (op1->type == OP_LABEL) { emit_branch(0xE8, 0, op1->label, false); return; }
        if (op1->type == OP_REG) {
            if (op1->reg >= 8) emit8(0x41);
            emit8(0xFF);
            emit8(0xD0 | (op1->reg & 7));
            return;
        }
        fatal("Invalid operand for call");
    }

    if (strcmp(mnem, "jmp") == 0) {
        if (op1->type == OP_LABEL) { emit_branch(0xE9, 0, op1->label, false); return; }
        if (op1->type == OP_REG) {
            if (op1->reg >= 8) emit8(0x41);
            emit8(0xFF);
            emit8(0xE0 | (op1->reg & 7));
            return;
        }
        fatal("Invalid operand for jmp");
    }

    struct { const char *name; uint8_t cc; } jcc_ops[] = {
        {"je",  0x84}, {"jz",  0x84},
        {"jne", 0x85}, {"jnz", 0x85},
        {"jb",  0x82}, {"jae", 0x83},
        {"jbe", 0x86}, {"ja",  0x87},
        {"jl",  0x8C}, {"jge", 0x8D},
        {"jle", 0x8E}, {"jg",  0x8F},
        {NULL, 0}
    };
    for (int i = 0; jcc_ops[i].name != NULL; i++) {
        if (strcmp(mnem, jcc_ops[i].name) == 0) {
            if (op1->type != OP_LABEL) fatal("Conditional jump requires label");
            emit_branch(0x0F, jcc_ops[i].cc, op1->label, true);
            return;
        }
    }

    if (strcmp(mnem, "movsd") == 0) {
        if (op1->type == OP_FREG && op2->type == OP_FREG) {
            emit8(0xF2);
            emit_rex(false, op1->reg, -1, op2->reg);
            emit8(0x0F); emit8(0x10);
            emit8(0xC0 | ((op1->reg & 7) << 3) | (op2->reg & 7));
            return;
        }
        if (op1->type == OP_FREG && op2->type == OP_MEM) {
            emit8(0xF2);
            emit_rex(false, op1->reg, op2->index, op2->rip_rel ? -1 : op2->base);
            emit8(0x0F); emit8(0x10);
            emit_modrm_mem(op1->reg, op2);
            return;
        }
        if (op1->type == OP_MEM && op2->type == OP_FREG) {
            emit8(0xF2);
            emit_rex(false, op2->reg, op1->index, op1->rip_rel ? -1 : op1->base);
            emit8(0x0F); emit8(0x11);
            emit_modrm_mem(op2->reg, op1);
            return;
        }
        fatal("Invalid operands for movsd");
    }

    struct { const char *name; uint8_t opc; } sse_ops[] = {
        {"addsd", 0x58}, {"mulsd", 0x59}, {"subsd", 0x5C}, {"divsd", 0x5E},
        {NULL, 0}
    };
    for (int i = 0; sse_ops[i].name != NULL; i++) {
        if (strcmp(mnem, sse_ops[i].name) == 0) {
            if (op1->type == OP_FREG && op2->type == OP_FREG) {
                emit8(0xF2);
                emit_rex(false, op1->reg, -1, op2->reg);
                emit8(0x0F); emit8(sse_ops[i].opc);
                emit8(0xC0 | ((op1->reg & 7) << 3) | (op2->reg & 7));
                return;
            }
            if (op1->type == OP_FREG && op2->type == OP_MEM) {
                emit8(0xF2);
                emit_rex(false, op1->reg, op2->index, op2->rip_rel ? -1 : op2->base);
                emit8(0x0F); emit8(sse_ops[i].opc);
                emit_modrm_mem(op1->reg, op2);
                return;
            }
            fatal("Invalid operands for SSE arithmetic");
        }
    }

    if (strcmp(mnem, "ucomisd") == 0) {
        if (op1->type == OP_FREG && op2->type == OP_FREG) {
            emit8(0x66);
            emit_rex(false, op1->reg, -1, op2->reg);
            emit8(0x0F); emit8(0x2E);
            emit8(0xC0 | ((op1->reg & 7) << 3) | (op2->reg & 7));
            return;
        }
        fatal("ucomisd requires f_reg, f_reg");
    }

    if (strcmp(mnem, "cvtsi2sd") == 0) {
        if (op1->type == OP_FREG && op2->type == OP_REG) {
            emit8(0xF2);
            emit_rex(true, op1->reg, -1, op2->reg);
            emit8(0x0F); emit8(0x2A);
            emit8(0xC0 | ((op1->reg & 7) << 3) | (op2->reg & 7));
            return;
        }
        fatal("cvtsi2sd requires f_reg, gpr");
    }

    if (strcmp(mnem, "cvttsd2si") == 0) {
        if (op1->type == OP_REG && op2->type == OP_FREG) {
            emit8(0xF2);
            emit_rex(true, op1->reg, -1, op2->reg);
            emit8(0x0F); emit8(0x2C);
            emit8(0xC0 | ((op1->reg & 7) << 3) | (op2->reg & 7));
            return;
        }
        fatal("cvttsd2si requires gpr, f_reg");
    }

    char err[256];
    snprintf(err, sizeof(err), "Unknown instruction '%s'", mnem);
    fatal(err);
}

/* ===================== директивы данных ===================== */

void parse_data_directive(const char *dir, char *rest) {
    if (current_sec == SEC_BSS) {
        int elem_size = (strcmp(dir, "resb") == 0) ? 1 :
                        (strcmp(dir, "resw") == 0) ? 2 :
                        (strcmp(dir, "resd") == 0) ? 4 :
                        (strcmp(dir, "resq") == 0) ? 8 : 0;
        if (!elem_size) fatal("Only resb/resw/resd/resq allowed in .bss");
        int64_t count;
        if (!parse_number(trim(rest), &count) || count < 0) fatal("Invalid count in .bss");
        bss_size += (uint64_t)count * (uint64_t)elem_size;
        return;
    }

    if (current_sec != SEC_DATA && current_sec != SEC_RODATA)
        fatal("Data definitions must be inside .data or .rodata");

    int elem_size = (strcmp(dir, "db") == 0) ? 1 :
                    (strcmp(dir, "dw") == 0) ? 2 :
                    (strcmp(dir, "dd") == 0) ? 4 :
                    (strcmp(dir, "dq") == 0) ? 8 : 0;
    if (!elem_size) fatal("Invalid data directive");

    char *p = rest;
    while (*p) {
        while (isspace((unsigned char)*p) || *p == ',') p++;
        if (!*p) break;

        if (*p == '"') {
            if (elem_size != 1) fatal("String literals only allowed in db");
            p++;
            while (*p && *p != '"') {
                uint8_t ch = (uint8_t)*p++;
                if (ch == '\\' && *p) {
                    char esc = *p++;
                    ch = (esc == 'n') ? '\n' :
                         (esc == 'r') ? '\r' :
                         (esc == 't') ? '\t' :
                         (esc == '0') ? '\0' :
                         (esc == '\\') ? '\\' :
                         (esc == '"') ? '"' : esc;
                }
                emit_byte_to_sec(current_sec, ch);
            }
            if (*p != '"') fatal("Unterminated string literal");
            p++;
        } else {
            /* токен данных произвольной длины */
            size_t start = 0;
            char *tok_start = p;
            while (*p && *p != ',') p++;
            size_t tok_len = (size_t)(p - tok_start);
            char *token = malloc(tok_len + 1);
            if (!token) fatal("Out of memory");
            memcpy(token, tok_start, tok_len);
            token[tok_len] = '\0';
            char *t = trim(token);

            int64_t val;
            if (parse_number(t, &val)) {
                for (int b = 0; b < elem_size; b++)
                    emit_byte_to_sec(current_sec, (uint8_t)((val >> (b * 8)) & 0xFF));
            } else if (elem_size == 8) {
                add_reloc(current_sec, get_sec_offset(current_sec), t, IMAGE_REL_AMD64_ADDR64);
                for (int b = 0; b < 8; b++) emit_byte_to_sec(current_sec, 0);
            } else {
                free(token);
                fatal("Invalid data value");
            }
            free(token);
        }
    }
}

/* ===================== разбор исходника ===================== */

/* читаем строку целиком, любой длины, без strchr '\n' (copy уже изменяем) */
void parse_source(const char *src) {
    char *copy = str_dup_cstr(src);
    current_sec = SEC_CODE;
    current_line = 0;

    char *line_start = copy;
    while (line_start && *line_start) {
        current_line++;
        char *next_line = strchr(line_start, '\n');
        if (next_line) *next_line = '\0';

        bool in_quotes = false;
        for (char *c = line_start; *c; c++) {
            if (*c == '"') in_quotes = !in_quotes;
            if (!in_quotes && (*c == ';' || *c == '#')) { *c = '\0'; break; }
        }

        char *line = trim(line_start);
        if (*line) {
            char *colon = strchr(line, ':');
            bool has_label = false;
            if (colon) {
                has_label = true;
                for (char *c = line; c < colon; c++) {
                    if (isspace((unsigned char)*c) || *c == '"' || *c == '[') {
                        has_label = false; break;
                    }
                }
            }
            if (has_label) {
                *colon = '\0';
                char *lbl = trim(line);
                if (!*lbl) fatal("Empty label name");
                define_label(lbl, current_sec, get_sec_offset(current_sec));
                line = trim(colon + 1);
            }

            if (*line) {
                /* мнемоника произвольной длины */
                char *p = line;
                while (*p && !isspace((unsigned char)*p)) p++;
                size_t mlen = (size_t)(p - line);
                char *word = malloc(mlen + 1);
                if (!word) fatal("Out of memory");
                for (size_t i = 0; i < mlen; i++)
                    word[i] = (char)tolower((unsigned char)line[i]);
                word[mlen] = '\0';
                char *rest = trim(p);

                if (strcmp(word, ".code") == 0 || strcmp(word, ".text") == 0) {
                    current_sec = SEC_CODE;
                } else if (strcmp(word, ".data") == 0) {
                    current_sec = SEC_DATA;
                } else if (strcmp(word, ".rodata") == 0) {
                    current_sec = SEC_RODATA;
                } else if (strcmp(word, ".bss") == 0) {
                    current_sec = SEC_BSS;
                } else if (strcmp(word, "extern") == 0) {
                    int idx = get_or_add_symbol(rest);
                    symbols[idx].is_global = true;
                } else if (strcmp(word, "global") == 0 || strcmp(word, "export") == 0) {
                    int idx = get_or_add_symbol(rest);
                    symbols[idx].is_global = true;
                } else if (strcmp(word, "db") == 0 || strcmp(word, "dw") == 0 ||
                           strcmp(word, "dd") == 0 || strcmp(word, "dq") == 0 ||
                           strcmp(word, "resb") == 0 || strcmp(word, "resw") == 0 ||
                           strcmp(word, "resd") == 0 || strcmp(word, "resq") == 0) {
                    parse_data_directive(word, rest);
                } else {
                    if (current_sec != SEC_CODE)
                        fatal("Instructions are only allowed in .code section");
                    Operand op1 = {0}, op2 = {0};
                    if (*rest) {
                        char *comma = strchr(rest, ',');
                        if (comma) {
                            *comma = '\0';
                            op1 = parse_operand(rest);
                            op2 = parse_operand(comma + 1);
                        } else {
                            op1 = parse_operand(rest);
                        }
                    }
                    assemble_instruction(word, &op1, &op2);
                    operand_free(&op1);
                    operand_free(&op2);
                }
                free(word);
            }
        }
        line_start = next_line ? (next_line + 1) : NULL;
    }
    free(copy);
}

/* ===================== запись COFF ===================== */

void write_coff_obj(const char *filename) {
    int main_idx = find_symbol("main");
    if (main_idx != -1 && symbols[main_idx].is_defined) symbols[main_idx].is_global = true;

    for (size_t i = 0; i < sym_count; i++) {
        if (!symbols[i].is_defined && !symbols[i].is_global) {
            fprintf(stderr, "L-ASM Error: Undefined symbol '%s' (missing extern?)\n",
                    symbols[i].name);
            exit(1);
        }
    }

    FILE *f = fopen(filename, "wb");
    if (!f) { perror("Cannot open output file"); exit(1); }

    int sec_map[5] = {0};
    int num_secs = 0;
    if (sec_code.size > 0)   sec_map[SEC_CODE]   = ++num_secs;
    if (sec_data.size > 0)   sec_map[SEC_DATA]   = ++num_secs;
    if (sec_rodata.size > 0) sec_map[SEC_RODATA] = ++num_secs;
    if (bss_size > 0)        sec_map[SEC_BSS]    = ++num_secs;

    uint32_t rel_cnt[5] = {0};
    for (size_t i = 0; i < reloc_count; i++) rel_cnt[relocs[i].section]++;

    uint64_t offset = sizeof(COFF_Header) + (uint64_t)num_secs * sizeof(COFF_SectionHeader);

    uint32_t ptr_code   = (sec_code.size > 0)   ? (uint32_t)offset : 0; offset += sec_code.size;
    uint32_t ptr_data   = (sec_data.size > 0)   ? (uint32_t)offset : 0; offset += sec_data.size;
    uint32_t ptr_rodata = (sec_rodata.size > 0) ? (uint32_t)offset : 0; offset += sec_rodata.size;

    uint32_t ptr_rel_code   = (rel_cnt[SEC_CODE] > 0)   ? (uint32_t)offset : 0; offset += (uint64_t)rel_cnt[SEC_CODE]   * sizeof(COFF_Relocation);
    uint32_t ptr_rel_data   = (rel_cnt[SEC_DATA] > 0)   ? (uint32_t)offset : 0; offset += (uint64_t)rel_cnt[SEC_DATA]   * sizeof(COFF_Relocation);
    uint32_t ptr_rel_rodata = (rel_cnt[SEC_RODATA] > 0) ? (uint32_t)offset : 0; offset += (uint64_t)rel_cnt[SEC_RODATA] * sizeof(COFF_Relocation);

    uint32_t ptr_symtab = (uint32_t)offset;

    COFF_Header hdr = {0};
    hdr.Machine = IMAGE_FILE_MACHINE_AMD64;
    hdr.NumberOfSections = (uint16_t)num_secs;
    hdr.PointerToSymbolTable = ptr_symtab;
    hdr.NumberOfSymbols = (uint32_t)sym_count;
    fwrite(&hdr, sizeof(hdr), 1, f);

    if (sec_code.size > 0) {
        COFF_SectionHeader sh = {0};
        memcpy(sh.Name, ".text", 5);
        sh.SizeOfRawData = (uint32_t)sec_code.size;
        sh.PointerToRawData = ptr_code;
        sh.PointerToRelocations = ptr_rel_code;
        sh.NumberOfRelocations = rel_cnt[SEC_CODE];
        sh.Characteristics = 0x60500020;
        fwrite(&sh, sizeof(sh), 1, f);
    }
    if (sec_data.size > 0) {
        COFF_SectionHeader sh = {0};
        memcpy(sh.Name, ".data", 5);
        sh.SizeOfRawData = (uint32_t)sec_data.size;
        sh.PointerToRawData = ptr_data;
        sh.PointerToRelocations = ptr_rel_data;
        sh.NumberOfRelocations = rel_cnt[SEC_DATA];
        sh.Characteristics = 0xC0300040;
        fwrite(&sh, sizeof(sh), 1, f);
    }
    if (sec_rodata.size > 0) {
        COFF_SectionHeader sh = {0};
        memcpy(sh.Name, ".rdata", 6);
        sh.SizeOfRawData = (uint32_t)sec_rodata.size;
        sh.PointerToRawData = ptr_rodata;
        sh.PointerToRelocations = ptr_rel_rodata;
        sh.NumberOfRelocations = rel_cnt[SEC_RODATA];
        sh.Characteristics = 0x40400040;
        fwrite(&sh, sizeof(sh), 1, f);
    }
    if (bss_size > 0) {
        COFF_SectionHeader sh = {0};
        memcpy(sh.Name, ".bss", 4);
        sh.SizeOfRawData = (uint32_t)bss_size;
        sh.Characteristics = 0xC0300080;
        fwrite(&sh, sizeof(sh), 1, f);
    }

    if (sec_code.size > 0)   fwrite(sec_code.data, 1, (size_t)sec_code.size, f);
    if (sec_data.size > 0)   fwrite(sec_data.data, 1, (size_t)sec_data.size, f);
    if (sec_rodata.size > 0) fwrite(sec_rodata.data, 1, (size_t)sec_rodata.size, f);

    int target_secs[] = { SEC_CODE, SEC_DATA, SEC_RODATA };
    for (int s = 0; s < 3; s++) {
        for (size_t i = 0; i < reloc_count; i++) {
            if (relocs[i].section == target_secs[s]) {
                COFF_Relocation cr = {0};
                cr.VirtualAddress = (uint32_t)relocs[i].offset;
                cr.SymbolTableIndex = (uint32_t)find_symbol(relocs[i].sym_name);
                cr.Type = relocs[i].type;
                fwrite(&cr, sizeof(cr), 1, f);
            }
        }
    }

    uint32_t strtab_cap = 4096;
    uint32_t strtab_size = 4;
    uint8_t *strtab = malloc(strtab_cap);
    if (!strtab) fatal("Out of memory allocating string table");

    for (size_t i = 0; i < sym_count; i++) {
        COFF_Symbol cs = {0};
        size_t len = strlen(symbols[i].name);
        if (len <= 8) {
            memcpy(cs.N.ShortName, symbols[i].name, len);
        } else {
            uint64_t need64 = (uint64_t)strtab_size + (uint64_t)len + 1;
            if (need64 > UINT32_MAX) fatal("String table too large for COFF");
            uint32_t need = (uint32_t)need64;
            if (need > strtab_cap) {
                while (strtab_cap < need) {
                    if (strtab_cap > UINT32_MAX / 2) fatal("String table too large");
                    strtab_cap *= 2;
                }
                uint8_t *np = realloc(strtab, strtab_cap);
                if (!np) fatal("Out of memory growing string table");
                strtab = np;
            }
            cs.N.LongName.Zeroes = 0;
            cs.N.LongName.Offset = strtab_size;
            memcpy(&strtab[strtab_size], symbols[i].name, len + 1);
            strtab_size += (uint32_t)(len + 1);
        }
        cs.Value = (uint32_t)symbols[i].offset;
        cs.SectionNumber = symbols[i].is_defined ? (int16_t)sec_map[symbols[i].section] : 0;
        cs.Type = (symbols[i].section == SEC_CODE) ? 0x20 : 0x00;
        cs.StorageClass = (symbols[i].is_global || !symbols[i].is_defined) ? 2 : 3;
        fwrite(&cs, sizeof(cs), 1, f);
    }

    memcpy(strtab, &strtab_size, 4);
    fwrite(strtab, 1, strtab_size, f);
    free(strtab);
    fclose(f);
}

/* ===================== main ===================== */

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: lasm <input.lasm> [-o output.obj]\n");
        return 1;
    }

    const char *in_file = argv[1];
    char *out_file = NULL;
    char default_out[4096];

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_file = argv[++i];
        }
    }

    if (!out_file) {
        /* имя по умолчанию — без лимита длины */
        size_t n = strlen(in_file);
        char *tmp = malloc(n + 8);
        if (!tmp) { fprintf(stderr, "L-ASM Error: out of memory\n"); return 1; }
        strcpy(tmp, in_file);
        char *dot = strrchr(tmp, '.');
        if (dot) *dot = '\0';
        strcat(tmp, ".obj");
        strncpy(default_out, tmp, sizeof(default_out) - 1);
        default_out[sizeof(default_out) - 1] = '\0';
        free(tmp);
        out_file = default_out;
    }

    FILE *f = fopen(in_file, "rb");
    if (!f) { perror("Cannot open input file"); return 1; }
    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);

    char *src = malloc((size_t)fsize + 1);
    if (!src) { fclose(f); fprintf(stderr, "L-ASM Error: out of memory\n"); return 1; }
    fread(src, 1, (size_t)fsize, f);
    src[fsize] = '\0';
    fclose(f);

    current_pass = 1;
    parse_source(src);

    sec_code.size = 0;
    sec_data.size = 0;
    sec_rodata.size = 0;
    bss_size = 0;
    reloc_count = 0;

    current_pass = 2;
    parse_source(src);

    write_coff_obj(out_file);
    free(src);
    printf("L-ASM: '%s' -> '%s' (code: %llu B, data: %llu B, rodata: %llu B, bss: %llu B)\n",
           in_file, out_file,
           (unsigned long long)sec_code.size,
           (unsigned long long)sec_data.size,
           (unsigned long long)sec_rodata.size,
           (unsigned long long)bss_size);
    return 0;
}