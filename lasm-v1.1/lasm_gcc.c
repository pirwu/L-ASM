#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <ctype.h>

#ifdef _WIN32
#include <windows.h>
#include <process.h>
#else
#error "This driver targets Windows (uses CreateProcess)."
#endif

#define MAX_ARGS 512
#define MAX_PATH_LEN 1024

static char g_lasm_path[MAX_PATH_LEN];
static char g_llink_path[MAX_PATH_LEN];

static void die(const char *msg) {
    fprintf(stderr, "lasm: error: %s\n", msg);
    exit(1);
}

static void die2(const char *msg, const char *arg) {
    fprintf(stderr, "lasm: error: %s '%s'\n", msg, arg);
    exit(1);
}

static int locate_tool(const char *tool_name, char *out, size_t out_cap) {
    char self[MAX_PATH_LEN];
    DWORD n = GetModuleFileNameA(NULL, self, (DWORD)sizeof(self));
    if (n > 0 && n < sizeof(self)) {
        char *slash = strrchr(self, '\\');
        if (!slash) slash = strrchr(self, '/');
        if (slash) {
            *(slash + 1) = '\0';
            snprintf(out, out_cap, "%s%s", self, tool_name);
            if (GetFileAttributesA(out) != INVALID_FILE_ATTRIBUTES) return 0;
        }
    }
    snprintf(out, out_cap, "%s", tool_name);
    char found[MAX_PATH_LEN];
    DWORD r = SearchPathA(NULL, tool_name, NULL, (DWORD)sizeof(found), found, NULL);
    if (r > 0) {
        snprintf(out, out_cap, "%s", found);
        return 0;
    }
    return -1;
}

static void append_quoted(char *dst, size_t cap, size_t *pos, const char *arg) {
    bool need = (*arg == '\0') || strpbrk(arg, " \t\"") != NULL;
    if (need && *pos < cap - 1) dst[(*pos)++] = '"';
    for (const char *p = arg; *p; p++) {
        if (*p == '"' && need) {
            if (*pos + 1 < cap) dst[(*pos)++] = '\\';
        }
        if (*pos < cap - 1) dst[(*pos)++] = *p;
        else break;
    }
    if (need) {
        size_t bs = 0;
        for (const char *p = arg + strlen(arg); p > arg && p[-1] == '\\'; p--) bs++;
        for (size_t i = 0; i < bs && *pos < cap - 1; i++) dst[(*pos)++] = '\\';
        if (*pos < cap - 1) dst[(*pos)++] = '"';
    }
    dst[*pos] = '\0';
}

static int run_tool(const char *exe, const char *cmdline, bool echo) {
    if (echo) {
        printf("  %s\n", cmdline);
    }
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));

    char *buf = _strdup(cmdline);
    if (!buf) die("out of memory");
    BOOL ok = CreateProcessA(
        exe, buf, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    free(buf);
    if (!ok) return -1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}


int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr,
            "Usage: lasm [options] file.lasm [file2.lasm ...] [-o out.exe]\n"
            "       lasm -c file.lasm [-o file.obj]\n"
            "Options:\n"
            "  -c            Compile only (produce .obj), do not link\n"
            "  -o <path>     Output file (.exe when linking, .obj with -c)\n"
            "  -L<dir>       Pass library search dir to llink\n"
            "  -l<lib>       Pass library name to llink\n"
            "  --subsystem <console|windows>\n"
            "  -v            Verbose (show each tool invocation)\n"
            "  --lasm <path> Override lasm1_1 executable\n"
            "  --llink <path> Override llink executable\n");
        return 1;
    }

    if (locate_tool("lasm1_1.exe", g_lasm_path, sizeof(g_lasm_path)) != 0) {
        die("cannot find lasm1_1.exe (put it next to this exe or in PATH)");
    }
    if (locate_tool("llink.exe", g_llink_path, sizeof(g_llink_path)) != 0) {
        die("cannot find llink.exe (put it next to this exe or in PATH)");
    }

    const char *inputs[MAX_ARGS];
    int input_count = 0;

    const char *link_opts[MAX_ARGS];
    int link_opt_count = 0;

    char out_file[MAX_PATH_LEN] = {0};
    bool compile_only = false;
    bool verbose = false;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "-c") == 0) {
            compile_only = true;
        } else if (strcmp(a, "-v") == 0) {
            verbose = true;
        } else if (strcmp(a, "-o") == 0 && i + 1 < argc) {
            snprintf(out_file, sizeof(out_file), "%s", argv[++i]);
        } else if (strcmp(a, "--lasm") == 0 && i + 1 < argc) {
            snprintf(g_lasm_path, sizeof(g_lasm_path), "%s", argv[++i]);
        } else if (strcmp(a, "--llink") == 0 && i + 1 < argc) {
            snprintf(g_llink_path, sizeof(g_llink_path), "%s", argv[++i]);
        } else if (strcmp(a, "-L") == 0 && i + 1 < argc) {
            link_opts[link_opt_count++] = "-L";
            link_opts[link_opt_count++] = argv[++i];
        } else if (strncmp(a, "-L", 2) == 0 && a[2]) {
            link_opts[link_opt_count++] = a;
        } else if (strcmp(a, "-l") == 0 && i + 1 < argc) {
            link_opts[link_opt_count++] = "-l";
            link_opts[link_opt_count++] = argv[++i];
        } else if (strncmp(a, "-l", 2) == 0 && a[2]) {
            link_opts[link_opt_count++] = a;
        } else if (strcmp(a, "--subsystem") == 0 && i + 1 < argc) {
            link_opts[link_opt_count++] = "--subsystem";
            link_opts[link_opt_count++] = argv[++i];
        } else if (a[0] == '-' && a[1]) {
            fprintf(stderr, "lasm: warning: unknown option '%s' (ignored)\n", a);
        } else {
            if (input_count < MAX_ARGS) inputs[input_count++] = a;
            else die("too many input files");
        }
    }

    if (input_count == 0) die("no input files");

    char **objs = calloc(input_count, sizeof(char *));
    if (!objs) die("out of memory");

    for (int i = 0; i < input_count; i++) {
        const char *in = inputs[i];
        size_t in_len = strlen(in);

        char obj_path[MAX_PATH_LEN];
        if (compile_only && input_count == 1 && out_file[0]) {
            snprintf(obj_path, sizeof(obj_path), "%s", out_file);
        } else {
            snprintf(obj_path, sizeof(obj_path), "%s", in);
            char *ext = strrchr(obj_path, '.');
            char *slash = strrchr(obj_path, '\\');
            if (!slash) slash = strrchr(obj_path, '/');
            if (ext && (!slash || ext > slash) &&
                _stricmp(ext, ".lasm") == 0) {
                snprintf(ext, sizeof(obj_path) - (size_t)(ext - obj_path), ".obj");
            } else {
                snprintf(obj_path + in_len, sizeof(obj_path) - in_len, ".obj");
            }
        }

        char cmd[65536];
        size_t pos = 0;
        cmd[0] = '\0';
        append_quoted(cmd, sizeof(cmd), &pos, g_lasm_path);
        pos = strlen(cmd);
        cmd[pos++] = ' ';
        append_quoted(cmd, sizeof(cmd), &pos, in);
        pos = strlen(cmd);
        cmd[pos++] = ' ';
        cmd[pos] = '\0';
        append_quoted(cmd, sizeof(cmd), &pos, "-o");
        pos = strlen(cmd);
        cmd[pos++] = ' ';
        cmd[pos] = '\0';
        append_quoted(cmd, sizeof(cmd), &pos, obj_path);

        if (verbose) printf("lasm: %s\n", cmd);
        int rc = run_tool(g_lasm_path, cmd, false);
        if (rc < 0) die2("failed to launch", g_lasm_path);
        if (rc != 0) {
            fprintf(stderr, "lasm: assembly failed for '%s' (exit %d)\n", in, rc);
            return rc;
        }
        objs[i] = _strdup(obj_path);
    }

    if (compile_only) {
        if (input_count == 1) {
        } else if (out_file[0]) {
            fprintf(stderr,
                "lasm: warning: -c with multiple inputs; '%s' not written (individual .obj files kept)\n",
                out_file);
        }
        for (int i = 0; i < input_count; i++) free(objs[i]);
        free(objs);
        return 0;
    }

    if (!out_file[0]) {
        snprintf(out_file, sizeof(out_file), "a.exe");
    }

    char cmd[65536];
    size_t pos = 0;
    cmd[0] = '\0';
    append_quoted(cmd, sizeof(cmd), &pos, g_llink_path);
    for (int i = 0; i < input_count; i++) {
        pos = strlen(cmd);
        cmd[pos++] = ' ';
        cmd[pos] = '\0';
        append_quoted(cmd, sizeof(cmd), &pos, objs[i]);
    }
    for (int i = 0; i < link_opt_count; i++) {
        pos = strlen(cmd);
        cmd[pos++] = ' ';
        cmd[pos] = '\0';
        append_quoted(cmd, sizeof(cmd), &pos, link_opts[i]);
    }
    pos = strlen(cmd);
    cmd[pos++] = ' ';
    cmd[pos] = '\0';
    append_quoted(cmd, sizeof(cmd), &pos, "-o");
    pos = strlen(cmd);
    cmd[pos++] = ' ';
    cmd[pos] = '\0';
    append_quoted(cmd, sizeof(cmd), &pos, out_file);

    if (verbose) printf("lasm: %s\n", cmd);
    int rc = run_tool(g_llink_path, cmd, false);
    if (rc < 0) die2("failed to launch", g_llink_path);

    for (int i = 0; i < input_count; i++) free(objs[i]);
    free(objs);

    if (rc != 0) {
        fprintf(stderr, "lasm: link failed (exit %d)\n", rc);
        return rc;
    }
    return 0;
}