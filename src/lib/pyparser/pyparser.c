// Spectra3D Script - Python executor (pure C, no Python API)
// Runs a system Python interpreter as a child process and captures its output.
// Requires python 3.10+.

#include "pyparser.h"

#include "internal/dict.h"
#include "internal/value.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32) || defined(__WIN32__) || defined(WIN32)
#include <windows.h>
#include <io.h>
#define popen _popen
#define pclose _pclose
#define DEV_NULL "nul"
#else
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#define DEV_NULL "/dev/null"
#endif

/* ------------------------------------------------------------------ */
/* helpers                                                            */
/* ------------------------------------------------------------------ */

static Value py_str(VM* vm, const char* s) {
    ObjString* os = string_new_cstr(vm, s);
    return value_obj(&os->obj);
}

static void py_dict_set_str(VM* vm, ObjDict* d, const char* key, Value v) {
    dict_set(vm, d, py_str(vm, key), v);
}

/* ------------------------------------------------------------------ */
/* path resolution                                                    */
/* ------------------------------------------------------------------ */

static int file_exists(const char* path) {
#if defined(_WIN32) || defined(__WIN32__) || defined(WIN32)
    return _access(path, 0) == 0;
#else
    return access(path, F_OK) == 0;
#endif
}

/* Resolve pyparse.get(name) / pyparse.get(mode, name):
   auto  -> name as-is, then python/name (+ ".py" / ".pyw")
   file  -> name as-is
   lib   -> python/name  (try as-is, then +".py" / ".pyw")
   The resolved mode is reported back in *out_mode. */
static int resolve_py_path(const char* mode, const char* name, char* out, size_t out_sz,
                           const char** out_mode) {
    if (out_mode) *out_mode = mode;

    if (strcmp(mode, "file") == 0) {
        snprintf(out, out_sz, "%s", name);
        return 1;
    }
    if (strcmp(mode, "auto") == 0 && *name) {
        snprintf(out, out_sz, "%s", name);
        if (file_exists(out)) {
            if (out_mode) *out_mode = "file";
            return 1;
        }
    }
    if (strcmp(mode, "auto") == 0 || strcmp(mode, "lib") == 0) {
        if (out_mode) *out_mode = "lib";
        snprintf(out, out_sz, "python/%s", name);
        if (file_exists(out)) return 1;
        snprintf(out, out_sz, "python/%s.py", name);
        if (file_exists(out)) return 1;
        snprintf(out, out_sz, "python/%s.pyw", name);
        if (file_exists(out)) return 1;
        if (strcmp(mode, "lib") == 0) return 0;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* python interpreter detection                                       */
/* ------------------------------------------------------------------ */

/* The candidate list is fixed, so using a shell here is safe. */
static int find_python(char* cmd, size_t cmd_sz) {
#if defined(_WIN32) || defined(__WIN32__) || defined(WIN32)
    const char* cands[] = { "python3", "python", "py" };
#else
    const char* cands[] = { "python3", "python" };
#endif
    for (size_t i = 0; i < sizeof(cands) / sizeof(cands[0]); i++) {
        char test[256];
        snprintf(test, sizeof(test), "%s --version 2>%s", cands[i], DEV_NULL);
        FILE* f = popen(test, "r");
        if (!f) continue;
        char buf[128];
        if (fgets(buf, sizeof(buf), f)) {
            pclose(f);
            snprintf(cmd, cmd_sz, "%s", cands[i]);
            return 1;
        }
        pclose(f);
    }
    return 0;
}

/* Get python version string, e.g. "3.11.5". Returns 1 on success. */
static int get_python_version(const char* cmd, char* out, size_t out_sz) {
    char test[256];
    snprintf(test, sizeof(test), "%s --version 2>%s", cmd, DEV_NULL);
    FILE* f = popen(test, "r");
    if (!f) return 0;
    char buf[128];
    if (!fgets(buf, sizeof(buf), f)) { pclose(f); return 0; }
    pclose(f);
    /* Parse "Python 3.11.5" -> "3.11.5" */
    const char* p = strstr(buf, "Python ");
    if (!p) return 0;
    p += 7;
    size_t n = 0;
    while (*p && (isdigit((unsigned char)*p) || *p == '.') && n + 1 < out_sz) {
        out[n++] = *p++;
    }
    out[n] = '\0';
    return n > 0;
}

/* Check if version >= 3.10. Version string like "3.11.5". */
static int version_ge_310(const char* ver) {
    int major = 0, minor = 0;
    sscanf(ver, "%d.%d", &major, &minor);
    if (major > 3) return 1;
    if (major == 3 && minor >= 10) return 1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* process execution - no shell, so script paths are never interpreted */
/* ------------------------------------------------------------------ */

#if defined(_WIN32) || defined(__WIN32__) || defined(WIN32)
// Appends one argument to a CreateProcess command line with proper quoting.
static void win_append_arg(char* dst, size_t cap, size_t* pos, const char* arg) {
    // No leading space: CreateProcess rejects a command line starting with one.
    if (*pos > 0) {
        if (*pos + 1 >= cap) return;
        dst[(*pos)++] = ' ';
    }

    int quote = (*arg == '\0');
    for (const char* p = arg; *p; ++p) {
        if (*p == ' ' || *p == '\t' || *p == '"') { quote = 1; break; }
    }
    if (!quote) {
        for (const char* p = arg; *p && *pos + 1 < cap; ++p) dst[(*pos)++] = *p;
    } else {
        if (*pos + 1 < cap) dst[(*pos)++] = '"';
        size_t bs = 0;
        for (const char* p = arg; *p; ++p) {
            if (*p == '\\') { bs++; continue; }
            if (*p == '"') {
                for (size_t i = 0; i < bs * 2 + 1 && *pos + 1 < cap; i++) dst[(*pos)++] = '\\';
                if (*pos + 1 < cap) dst[(*pos)++] = '"';
            } else {
                for (size_t i = 0; i < bs && *pos + 1 < cap; i++) dst[(*pos)++] = '\\';
                if (*pos + 1 < cap) dst[(*pos)++] = *p;
            }
            bs = 0;
        }
        for (size_t i = 0; i < bs * 2 && *pos + 1 < cap; i++) dst[(*pos)++] = '\\';
        if (*pos + 1 < cap) dst[(*pos)++] = '"';
    }
    dst[*pos] = '\0';
}
#endif

/* Grow buf so that "len + extra + 1" bytes fit. Returns 0 on OOM. */
static int output_grow(char** buf, size_t* cap, size_t len, size_t extra) {
    if (len + extra + 1 <= *cap) return 1;
    while (len + extra + 1 > *cap) {
        if (*cap > (size_t)-1 / 2) return 0;
        *cap *= 2;
    }
    char* grown = (char*)realloc(*buf, *cap);
    if (!grown) return 0;
    *buf = grown;
    return 1;
}

/* Runs a python script and captures stdout+stderr. Returns the exit code. */
static int run_python(const char* cmd, const char* script_path, char** out_buf) {
    size_t cap = 4096;
    size_t len = 0;
    char* buf = (char*)malloc(cap);
    if (!buf) return -1;
    char chunk[1024];

#if defined(_WIN32) || defined(__WIN32__) || defined(WIN32)
    char cmdline[8192];
    size_t pos = 0;
    cmdline[0] = '\0';
    win_append_arg(cmdline, sizeof(cmdline), &pos, cmd);
    win_append_arg(cmdline, sizeof(cmdline), &pos, script_path);

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRead = NULL, hWrite = NULL;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) { free(buf); return -1; }
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    BOOL ok = CreateProcessA(NULL, cmdline, NULL, NULL, TRUE,
                             CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(hWrite);
    if (!ok) {
        CloseHandle(hRead);
        free(buf);
        return -1;
    }

    DWORD got = 0;
    while (ReadFile(hRead, chunk, (DWORD)sizeof(chunk), &got, NULL) && got > 0) {
        if (!output_grow(&buf, &cap, len, (size_t)got)) break;
        memcpy(buf + len, chunk, (size_t)got);
        len += (size_t)got;
    }
    CloseHandle(hRead);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    int exit_code = (int)code;
#else
    int fds[2];
    if (pipe(fds) != 0) { free(buf); return -1; }
    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        free(buf);
        return -1;
    }
    if (pid == 0) {
        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);
        close(fds[0]);
        close(fds[1]);
        execlp(cmd, cmd, script_path, (char*)NULL);
        _exit(127);
    }
    close(fds[1]);

    ssize_t got;
    while ((got = read(fds[0], chunk, sizeof(chunk))) > 0) {
        if (!output_grow(&buf, &cap, len, (size_t)got)) break;
        memcpy(buf + len, chunk, (size_t)got);
        len += (size_t)got;
    }
    close(fds[0]);

    int status = 0;
    waitpid(pid, &status, 0);
    int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif

    buf[len] = '\0';
    *out_buf = buf;
    return exit_code;
}

/* ------------------------------------------------------------------ */
/* native binding                                                     */
/* ------------------------------------------------------------------ */

static const char* arg_str(VM* vm, Value v, const char* fn) {
    if (v.type != VAL_STRING) {
        vm_runtime_error(vm, 0, "'%s' expects a string", fn);
        return NULL;
    }
    return ((ObjString*)v.as.obj)->chars;
}

Value sps_pyparse_get(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc < 1) {
        vm_runtime_error(vm, 0, "pyparse.get expects a path (and an optional mode)");
        return value_nil();
    }
    // One argument: auto-detect file/lib. Two: explicit mode for compatibility.
    const char* mode = "auto";
    const char* name = NULL;
    if (argc >= 2) {
        mode = arg_str(vm, args[0], "pyparse.get");
        if (!mode) return value_nil();
        name = arg_str(vm, args[1], "pyparse.get");
    } else {
        name = arg_str(vm, args[0], "pyparse.get");
    }
    if (!name) return value_nil();

    char path[1024];
    const char* resolved_mode = mode;
    if (!resolve_py_path(mode, name, path, sizeof(path), &resolved_mode)) {
        vm_runtime_error(vm, 0, "pyparse.get: cannot find '%s' (%s)", name, mode);
        return value_nil();
    }

    if (!file_exists(path)) {
        vm_runtime_error(vm, 0, "pyparse.get: file not found '%s'", path);
        return value_nil();
    }

    char py_cmd[64];
    if (!find_python(py_cmd, sizeof(py_cmd))) {
        vm_runtime_error(vm, 0, "pyparse.get: python interpreter not found");
        return value_nil();
    }

    char ver[32];
    if (!get_python_version(py_cmd, ver, sizeof(ver)) || !version_ge_310(ver)) {
        vm_runtime_error(vm, 0, "pyparse.get: python 3.10+ required (found %s)", ver[0] ? ver : "unknown");
        return value_nil();
    }

    char* output = NULL;
    int exit_code = run_python(py_cmd, path, &output);

    ObjDict* result = dict_new(vm);
    py_dict_set_str(vm, result, "mode", py_str(vm, resolved_mode));
    py_dict_set_str(vm, result, "path", py_str(vm, path));
    py_dict_set_str(vm, result, "python", py_str(vm, py_cmd));
    py_dict_set_str(vm, result, "version", py_str(vm, ver));
    py_dict_set_str(vm, result, "exit_code", value_int(exit_code));
    py_dict_set_str(vm, result, "output", output ? py_str(vm, output) : py_str(vm, ""));
    free(output);

    return value_obj(&result->obj);
}

void sps_pyparse_init(VM* vm) {
    vm_register_native(vm, "pyparse_get", sps_pyparse_get, NULL);
}
