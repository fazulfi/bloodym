#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "jsc_unlock.h"
#include "quickjs.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BYM_JSC_MAX_SCRIPT (16 * 1024 * 1024)
#define BYM_JSC_MAX_OUTPUT (1024 * 1024)

static const char BYM_SHIM[] =
    "function require(name) { return (lib.lib ?? lib)[name]; }\n"
    "globalThis.structuredClone ??= x => JSON.parse(JSON.stringify(x));";

static const char BYM_PREPARE[] =
    "jsc.default({type: 'player', player: given[0], requests: [], output_preprocessed: true}).preprocessed_player";

static SRWLOCK g_mu = SRWLOCK_INIT;
static JSRuntime *g_rt;
static JSContext *g_ctx;
static JSValue g_solver;
static bool g_has_solver;
static char *g_path;
static uint64_t g_mtime;
static int64_t g_size;

static bool has_conts(const uint8_t *s, size_t n, size_t len) {
    if (n < len) return false;
    for (size_t i = 1; i < len; i++) {
        if ((s[i] & 0xc0u) != 0x80u) return false;
    }
    return true;
}

static size_t utf8_multi_len(uint8_t b) {
    if (b < 0xc2u) return 0;
    if (b <= 0xdfu) return 2;
    if (b <= 0xefu) return 3;
    return b <= 0xf4u ? 4 : 0;
}

static size_t utf8_len(uint8_t b) {
    if (b == 0) return 0;
    if (b <= 0x7fu) return 1;
    return utf8_multi_len(b);
}

static bool utf8_second_ok(uint8_t b0, uint8_t b1) {
    if (b0 == 0xe0u) return b1 >= 0xa0u;
    if (b0 == 0xedu) return b1 < 0xa0u;
    if (b0 == 0xf0u) return b1 >= 0x90u;
    if (b0 == 0xf4u) return b1 < 0x90u;
    return true;
}

static size_t utf8_step(const uint8_t *s, size_t n) {
    size_t len = utf8_len(s[0]);
    if (len <= 1) return len;
    if (!has_conts(s, n, len)) return 0;
    return utf8_second_ok(s[0], s[1]) ? len : 0;
}

static bool valid_utf8(const uint8_t *s, size_t len) {
    size_t i = 0;
    while (i < len) {
        size_t step = utf8_step(s + i, len - i);
        if (step == 0) return false;
        i += step;
    }
    return true;
}

static bool has_utf8_text(const char *s) {
    if (!s || !s[0]) return false;
    return valid_utf8((const uint8_t *)s, strlen(s));
}

static void clear_exception(JSContext *ctx) {
    if (!ctx) return;
    JSValue exc = JS_GetException(ctx);
    JS_FreeValue(ctx, exc);
}

static char *read_text(const char *path, size_t size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *buf = (char *)malloc(size + 1u);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t got = fread(buf, 1, size, f);
    int extra = fgetc(f);
    fclose(f);
    if (got != size || extra != EOF || !valid_utf8((const uint8_t *)buf, size)) {
        free(buf);
        return NULL;
    }
    buf[size] = '\0';
    return buf;
}

static bool file_info(const char *path, uint64_t *mtime, int64_t *size) {
    WIN32_FILE_ATTRIBUTE_DATA info;
    wchar_t wide[MAX_PATH * 4];
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, MAX_PATH * 4);
    if (n <= 0) return false;
    if (!GetFileAttributesExW(wide, GetFileExInfoStandard, &info)) return false;
    if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    *mtime = ((uint64_t)info.ftLastWriteTime.dwHighDateTime << 32) | info.ftLastWriteTime.dwLowDateTime;
    *size = ((int64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    return true;
}

static bool has_asset(const char *dir) {
    char path[MAX_PATH * 4];
    int n = snprintf(path, sizeof(path), "%s/lib.min.js", dir);
    if (n <= 0 || (size_t)n >= sizeof(path)) return false;
    wchar_t wide[MAX_PATH * 4];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, MAX_PATH * 4) <= 0) return false;
    DWORD attr = GetFileAttributesW(wide);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static bool copy_found(const char *dir, char *out, size_t cap) {
    if (!has_asset(dir)) return false;
    snprintf(out, cap, "%s", dir);
    return true;
}

static bool solver_from_env(char *out, size_t cap) {
    char dir[MAX_PATH * 4];
    DWORD n = GetEnvironmentVariableA("BLOODYM_SOLVER_DIR", dir, sizeof(dir));
    if (n == 0 || n >= sizeof(dir)) return false;
    return copy_found(dir, out, cap);
}

static bool solver_beside_module(char *out, size_t cap) {
    char module[MAX_PATH * 4];
    char dir[MAX_PATH * 4];
    DWORD m = GetModuleFileNameA(NULL, module, sizeof(module));
    if (m == 0 || m >= sizeof(module)) return false;
    char *slash = strrchr(module, '\\');
    if (!slash) return false;
    *slash = '\0';
    snprintf(dir, sizeof(dir), "%s/assets/solver", module);
    if (copy_found(dir, out, cap)) return true;
    snprintf(dir, sizeof(dir), "%s/../assets/solver", module);
    if (copy_found(dir, out, cap)) return true;
    snprintf(dir, sizeof(dir), "%s/../../assets/solver", module);
    return copy_found(dir, out, cap);
}

static bool solver_from_cwd(char *out, size_t cap) {
    char dir[MAX_PATH * 4];
    if (GetCurrentDirectoryA(sizeof(dir), dir) == 0) return false;
    for (int up = 0; up < 8; up++) {
        char probe[MAX_PATH * 4];
        snprintf(probe, sizeof(probe), "%s/assets/solver", dir);
        if (copy_found(probe, out, cap)) return true;
        char *slash = strrchr(dir, '\\');
        if (!slash) return false;
        *slash = '\0';
    }
    return false;
}

static bool find_solver_dir(char *out, size_t cap) {
    if (solver_from_env(out, cap)) return true;
    if (solver_beside_module(out, cap)) return true;
    return solver_from_cwd(out, cap);
}

static void drop_solver(void) {
    if (g_ctx && g_has_solver) JS_FreeValue(g_ctx, g_solver);
    g_has_solver = false;
    free(g_path);
    g_path = NULL;
    g_mtime = 0;
    g_size = 0;
}

static void drop_all(void) {
    drop_solver();
    if (g_ctx) JS_FreeContext(g_ctx);
    if (g_rt) JS_FreeRuntime(g_rt);
    g_ctx = NULL;
    g_rt = NULL;
}

static bool eval_source(const char *code, size_t len, const char *name) {
    JSValue val = JS_Eval(g_ctx, code, len, name, JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(val)) {
        clear_exception(g_ctx);
        return false;
    }
    JS_FreeValue(g_ctx, val);
    return true;
}

static bool join_path(char *out, size_t cap, const char *dir, const char *name) {
    int n = snprintf(out, cap, "%s/%s", dir, name);
    return n > 0 && (size_t)n < cap;
}

static bool asset_size(const char *path, int64_t *size) {
    WIN32_FILE_ATTRIBUTE_DATA info;
    wchar_t wide[MAX_PATH * 4];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, MAX_PATH * 4) <= 0) return false;
    if (!GetFileAttributesExW(wide, GetFileExInfoStandard, &info)) return false;
    *size = ((int64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    return true;
}

static bool eval_asset(const char *dir, const char *name) {
    char path[MAX_PATH * 4];
    if (!join_path(path, sizeof(path), dir, name)) return false;
    int64_t size = 0;
    if (!asset_size(path, &size)) return false;
    if (size <= 0 || size > BYM_JSC_MAX_SCRIPT) return false;
    char *code = read_text(path, (size_t)size);
    if (!code) return false;
    bool ok = eval_source(code, (size_t)size, name);
    free(code);
    return ok;
}

static bool start_runtime(void) {
    g_rt = JS_NewRuntime();
    if (!g_rt) return false;
    JS_SetMemoryLimit(g_rt, 256u * 1024u * 1024u);
    JS_SetMaxStackSize(g_rt, 8u * 1024u * 1024u);
    g_ctx = JS_NewContext(g_rt);
    return g_ctx != NULL;
}

static bool load_solver_assets(const char *dir) {
    if (!eval_asset(dir, "lib.min.js")) return false;
    if (!eval_source(BYM_SHIM, sizeof(BYM_SHIM) - 1u, "shim")) return false;
    return eval_asset(dir, "core.min.js");
}

static bool ensure_context(void) {
    char dir[MAX_PATH * 4];
    if (g_ctx) return true;
    if (!find_solver_dir(dir, sizeof(dir))) return false;
    if (!start_runtime() || !load_solver_assets(dir)) {
        drop_all();
        return false;
    }
    return true;
}

static bool set_given(const char *text, size_t len) {
    JSValue global = JS_GetGlobalObject(g_ctx);
    JSValue arr = JS_NewArray(g_ctx);
    if (JS_IsException(arr)) {
        JS_FreeValue(g_ctx, global);
        return false;
    }
    JSValue str = JS_NewStringLen(g_ctx, text, len);
    if (JS_IsException(str)) {
        JS_FreeValue(g_ctx, global);
        JS_FreeValue(g_ctx, arr);
        return false;
    }
    JS_SetPropertyUint32(g_ctx, arr, 0, str);
    JS_SetPropertyStr(g_ctx, global, "given", arr);
    JS_FreeValue(g_ctx, global);
    return true;
}

static char *copy_js_string(JSValue val, size_t max_len) {
    size_t len = 0;
    const char *text = JS_ToCStringLen(g_ctx, &len, val);
    if (!text) return NULL;
    char *copy = NULL;
    if (len > 0 && len <= max_len) {
        copy = (char *)malloc(len + 1u);
        if (copy) {
            memcpy(copy, text, len);
            copy[len] = '\0';
        }
    }
    JS_FreeCString(g_ctx, text);
    return copy;
}

static char *prepare_solver(const char *raw, size_t len) {
    if (!set_given(raw, len)) return NULL;
    JSValue out = JS_Eval(g_ctx, BYM_PREPARE, sizeof(BYM_PREPARE) - 1u, "prepare", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(out)) {
        clear_exception(g_ctx);
        return NULL;
    }
    char *copy = NULL;
    if (JS_IsString(out)) copy = copy_js_string(out, BYM_JSC_MAX_SCRIPT);
    JS_FreeValue(g_ctx, out);
    return copy;
}

static bool install_solver(const char *code, size_t len) {
    size_t cap = len + 32u;
    char *wrap = (char *)malloc(cap);
    if (!wrap) return false;
    int n = snprintf(wrap, cap, "(function(_result){");
    size_t head = (size_t)n;
    memcpy(wrap + head, code, len);
    memcpy(wrap + head + len, "\n})", 3u);
    JSValue fn = JS_Eval(g_ctx, wrap, head + len + 3u, "solver", JS_EVAL_TYPE_GLOBAL);
    free(wrap);
    if (JS_IsException(fn)) {
        clear_exception(g_ctx);
        return false;
    }
    JSValue solver = JS_NewObject(g_ctx);
    if (JS_IsException(solver)) {
        clear_exception(g_ctx);
        JS_FreeValue(g_ctx, fn);
        return false;
    }
    JSValue arg = solver;
    JSValue res = JS_Call(g_ctx, fn, JS_UNDEFINED, 1u, &arg);
    JS_FreeValue(g_ctx, fn);
    if (JS_IsException(res)) {
        clear_exception(g_ctx);
        JS_FreeValue(g_ctx, solver);
        return false;
    }
    JS_FreeValue(g_ctx, res);
    g_solver = solver;
    g_has_solver = true;
    return true;
}

static bool solver_file(const char *path, uint64_t *mtime, int64_t *size) {
    if (!file_info(path, mtime, size)) return false;
    return *size > 0 && *size <= BYM_JSC_MAX_SCRIPT;
}

static bool solver_cached(const char *path, uint64_t mtime, int64_t size) {
    if (!g_has_solver || !g_path) return false;
    if (strcmp(g_path, path) != 0) return false;
    return g_mtime == mtime && g_size == size;
}

static bool build_solver(const char *path, int64_t size) {
    char *raw = read_text(path, (size_t)size);
    if (!raw) return false;
    char *code = prepare_solver(raw, (size_t)size);
    free(raw);
    if (!code) return false;
    bool ok = install_solver(code, strlen(code));
    free(code);
    return ok;
}

static bool remember_solver(const char *path, uint64_t mtime, int64_t size) {
    g_path = _strdup(path);
    if (!g_path) return false;
    g_mtime = mtime;
    g_size = size;
    return true;
}

static bool load_solver(const char *path) {
    uint64_t mtime = 0;
    int64_t size = 0;
    if (!solver_file(path, &mtime, &size)) return false;
    if (solver_cached(path, mtime, size)) return true;
    drop_solver();
    if (!ensure_context()) return false;
    if (!build_solver(path, size)) return false;
    if (remember_solver(path, mtime, size)) return true;
    drop_solver();
    return false;
}

static JSValue solver_method(const char *method) {
    JSValue fn = JS_GetPropertyStr(g_ctx, g_solver, method);
    if (JS_IsException(fn)) {
        clear_exception(g_ctx);
        return JS_UNDEFINED;
    }
    if (!JS_IsFunction(g_ctx, fn)) {
        JS_FreeValue(g_ctx, fn);
        return JS_UNDEFINED;
    }
    return fn;
}

static char *call_solver(const char *method, const char *arg) {
    JSValue fn = solver_method(method);
    if (JS_IsUndefined(fn)) return NULL;
    JSValue val = JS_NewString(g_ctx, arg);
    JSValue res = JS_Call(g_ctx, fn, g_solver, 1u, &val);
    JS_FreeValue(g_ctx, val);
    JS_FreeValue(g_ctx, fn);
    if (JS_IsException(res)) {
        clear_exception(g_ctx);
        return NULL;
    }
    char *copy = NULL;
    if (JS_IsString(res)) copy = copy_js_string(res, BYM_JSC_MAX_OUTPUT);
    JS_FreeValue(g_ctx, res);
    return copy;
}

static int32_t write_pair(const char *first, const char *second, uint8_t *out, int32_t cap) {
    int n = snprintf((char *)out, (size_t)cap, "%s\n%s\n", first, second);
    return n > 0 && n < cap ? (int32_t)n : -1;
}

static bool args_ok(const char *script, const char *sig, const char *pace, const uint8_t *out, int32_t cap) {
    if (!out || cap <= 4) return false;
    if (!has_utf8_text(script)) return false;
    if (!has_utf8_text(sig)) return false;
    return has_utf8_text(pace);
}

static int32_t solve_pair(const char *script, const char *sig, const char *pace, uint8_t *out, int32_t cap) {
    int32_t written = -1;
    if (!load_solver(script)) return written;
    char *first = call_solver("sig", sig);
    char *second = first ? call_solver("n", pace) : NULL;
    if (first && second) written = write_pair(first, second, out, cap);
    else drop_solver();
    free(first);
    free(second);
    return written;
}

int32_t bym_jsc_unlock(const char *script, const char *sig, const char *pace, uint8_t *out, int32_t cap) {
    if (!args_ok(script, sig, pace, out, cap)) return -1;
    AcquireSRWLockExclusive(&g_mu);
    int32_t written = solve_pair(script, sig, pace, out, cap);
    ReleaseSRWLockExclusive(&g_mu);
    return written;
}
