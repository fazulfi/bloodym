#define _POSIX_C_SOURCE 200809L

#include "jsc_unlock.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define BYM_JSC_MAX_SCRIPT (16 * 1024 * 1024)

typedef struct OpaqueJSContext *JSGlobalContextRef;
typedef const struct OpaqueJSContext *JSContextRef;
typedef struct OpaqueJSString *JSStringRef;
typedef const struct OpaqueJSValue *JSValueRef;
typedef struct OpaqueJSValue *JSObjectRef;
typedef struct OpaqueJSClass *JSClassRef;

typedef struct {
    JSGlobalContextRef (*ctx_create)(JSClassRef);
    void (*ctx_release)(JSGlobalContextRef);
    JSStringRef (*str_create)(const char *);
    void (*str_release)(JSStringRef);
    size_t (*str_max_utf8)(JSStringRef);
    size_t (*str_get_utf8)(JSStringRef, char *, size_t);
    JSObjectRef (*obj_make)(JSContextRef, JSClassRef, void *);
    JSObjectRef (*obj_make_fn)(JSContextRef, JSStringRef, unsigned, const JSStringRef *, JSStringRef, JSStringRef, int, JSValueRef *);
    JSValueRef (*obj_get_prop)(JSContextRef, JSObjectRef, JSStringRef, JSValueRef *);
    bool (*obj_is_fn)(JSContextRef, JSObjectRef);
    JSValueRef (*obj_call)(JSContextRef, JSObjectRef, JSObjectRef, size_t, const JSValueRef *, JSValueRef *);
    JSValueRef (*val_make_str)(JSContextRef, JSStringRef);
    bool (*val_is_str)(JSContextRef, JSValueRef);
    bool (*val_is_obj)(JSContextRef, JSValueRef);
    JSObjectRef (*val_to_obj)(JSContextRef, JSValueRef, JSValueRef *);
    JSStringRef (*val_to_str)(JSContextRef, JSValueRef, JSValueRef *);
    void (*val_protect)(JSContextRef, JSValueRef);
    void (*val_unprotect)(JSContextRef, JSValueRef);
} JscApi;

typedef struct {
    const char *name;
    size_t off;
} JscSym;

static const JscSym g_syms[] = {
    { "JSGlobalContextCreate", offsetof(JscApi, ctx_create) },
    { "JSGlobalContextRelease", offsetof(JscApi, ctx_release) },
    { "JSStringCreateWithUTF8CString", offsetof(JscApi, str_create) },
    { "JSStringRelease", offsetof(JscApi, str_release) },
    { "JSStringGetMaximumUTF8CStringSize", offsetof(JscApi, str_max_utf8) },
    { "JSStringGetUTF8CString", offsetof(JscApi, str_get_utf8) },
    { "JSObjectMake", offsetof(JscApi, obj_make) },
    { "JSObjectMakeFunction", offsetof(JscApi, obj_make_fn) },
    { "JSObjectGetProperty", offsetof(JscApi, obj_get_prop) },
    { "JSObjectIsFunction", offsetof(JscApi, obj_is_fn) },
    { "JSObjectCallAsFunction", offsetof(JscApi, obj_call) },
    { "JSValueMakeString", offsetof(JscApi, val_make_str) },
    { "JSValueIsString", offsetof(JscApi, val_is_str) },
    { "JSValueIsObject", offsetof(JscApi, val_is_obj) },
    { "JSValueToObject", offsetof(JscApi, val_to_obj) },
    { "JSValueToStringCopy", offsetof(JscApi, val_to_str) },
    { "JSValueProtect", offsetof(JscApi, val_protect) },
    { "JSValueUnprotect", offsetof(JscApi, val_unprotect) },
};

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static JscApi g_api;
static int g_api_state;
static JSGlobalContextRef g_ctx;
static JSObjectRef g_solver;
static char *g_path;
static struct timespec g_mtime;
static off_t g_size;

static bool bind_all_syms(void *lib, JscApi *out) {
    for (size_t i = 0; i < sizeof(g_syms) / sizeof(g_syms[0]); i++) {
        void *sym = dlsym(lib, g_syms[i].name);
        if (!sym) return false;
        memcpy((uint8_t *)out + g_syms[i].off, &sym, sizeof(sym));
    }
    return true;
}

static bool try_open_lib(const char *soname) {
    void *lib = dlopen(soname, RTLD_LAZY | RTLD_LOCAL);
    if (!lib) return false;
    JscApi tmp;
    memset(&tmp, 0, sizeof(tmp));
    if (bind_all_syms(lib, &tmp)) {
        g_api = tmp;
        return true;
    }
    dlclose(lib);
    return false;
}

static bool ensure_api(void) {
    if (g_api_state != 0) return g_api_state > 0;
    static const char *const libs[3] = {
        "libjavascriptcoregtk-4.1.so.0",
        "libjavascriptcoregtk-6.0.so.1",
        "libjavascriptcoregtk-4.0.so.18",
    };
    for (size_t i = 0; i < 3; i++) {
        if (try_open_lib(libs[i])) {
            g_api_state = 1;
            return true;
        }
    }
    g_api_state = -1;
    return false;
}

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

static bool same_mtime(struct timespec a, struct timespec b) {
    return a.tv_sec == b.tv_sec && a.tv_nsec == b.tv_nsec;
}

static bool cache_hits(const char *path, const struct stat *st) {
    if (!g_ctx || !g_solver || !g_path) return false;
    return strcmp(g_path, path) == 0 && same_mtime(g_mtime, st->st_mtim) && g_size == st->st_size;
}

static void drop_cache(void) {
    if (g_ctx && g_solver) g_api.val_unprotect(g_ctx, g_solver);
    if (g_ctx) g_api.ctx_release(g_ctx);
    free(g_path);
    g_ctx = NULL;
    g_solver = NULL;
    g_path = NULL;
    g_mtime = (struct timespec){ 0, 0 };
    g_size = 0;
}

static char *read_script(const char *path, size_t size) {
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

static bool run_script_body(JSGlobalContextRef ctx, JSObjectRef solver, const char *code) {
    JSStringRef param = g_api.str_create("_result");
    JSStringRef body = g_api.str_create(code);
    JSValueRef exc = NULL;
    JSObjectRef fn = g_api.obj_make_fn(ctx, NULL, 1u, &param, body, NULL, 1, &exc);
    g_api.str_release(param);
    g_api.str_release(body);
    if (!fn || exc) return false;
    JSValueRef arg = solver;
    g_api.obj_call(ctx, fn, NULL, 1u, &arg, &exc);
    return exc == NULL;
}

static bool store_solver(JSGlobalContextRef ctx, JSObjectRef solver, const char *path, const struct stat *st) {
    char *copy = strdup(path);
    if (!copy) {
        g_api.ctx_release(ctx);
        return false;
    }
    g_api.val_protect(ctx, solver);
    g_ctx = ctx;
    g_solver = solver;
    g_path = copy;
    g_mtime = st->st_mtim;
    g_size = st->st_size;
    return true;
}

static bool eval_solver(const char *path, const struct stat *st) {
    char *code = read_script(path, (size_t)st->st_size);
    if (!code) return false;
    JSGlobalContextRef ctx = g_api.ctx_create(NULL);
    JSObjectRef solver = ctx ? g_api.obj_make(ctx, NULL, NULL) : NULL;
    bool ok = solver && run_script_body(ctx, solver, code);
    free(code);
    if (ok) return store_solver(ctx, solver, path, st);
    if (ctx) g_api.ctx_release(ctx);
    return false;
}

static bool load_solver(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return false;
    if (st.st_size <= 0 || st.st_size > BYM_JSC_MAX_SCRIPT) return false;
    if (cache_hits(path, &st)) return true;
    drop_cache();
    return eval_solver(path, &st);
}

static JSObjectRef as_function(JSValueRef val) {
    if (!val || !g_api.val_is_obj(g_ctx, val)) return NULL;
    JSValueRef exc = NULL;
    JSObjectRef fn = g_api.val_to_obj(g_ctx, val, &exc);
    return !exc && fn && g_api.obj_is_fn(g_ctx, fn) ? fn : NULL;
}

static JSObjectRef lookup_method(const char *method) {
    JSStringRef key = g_api.str_create(method);
    JSValueRef exc = NULL;
    JSValueRef val = g_api.obj_get_prop(g_ctx, g_solver, key, &exc);
    g_api.str_release(key);
    return exc ? NULL : as_function(val);
}

static char *copy_js_string(JSStringRef js) {
    size_t cap = g_api.str_max_utf8(js);
    char *buf = cap > 1u ? (char *)malloc(cap) : NULL;
    if (buf) g_api.str_get_utf8(js, buf, cap);
    g_api.str_release(js);
    if (buf && buf[0]) return buf;
    free(buf);
    return NULL;
}

static char *js_value_to_cstr(JSValueRef val) {
    if (!val || !g_api.val_is_str(g_ctx, val)) return NULL;
    JSValueRef exc = NULL;
    JSStringRef js = g_api.val_to_str(g_ctx, val, &exc);
    return exc || !js ? NULL : copy_js_string(js);
}

static char *call_solver(const char *method, const char *arg) {
    JSObjectRef fn = lookup_method(method);
    if (!fn) return NULL;
    JSStringRef s = g_api.str_create(arg);
    JSValueRef arg_val = g_api.val_make_str(g_ctx, s);
    g_api.str_release(s);
    JSValueRef exc = NULL;
    JSValueRef res = g_api.obj_call(g_ctx, fn, g_solver, 1u, &arg_val, &exc);
    return exc ? NULL : js_value_to_cstr(res);
}

static int32_t write_pair(const char *first, const char *second, uint8_t *out, int32_t cap) {
    int n = snprintf((char *)out, (size_t)cap, "%s\n%s\n", first, second);
    return n > 0 && n < cap ? (int32_t)n : -1;
}

static bool has_utf8_text(const char *s) {
    if (!s || !s[0]) return false;
    return valid_utf8((const uint8_t *)s, strlen(s));
}

static bool valid_args(const char *script, const char *sig, const char *pace, uint8_t *out, int32_t cap) {
    return has_utf8_text(script) && has_utf8_text(sig) && has_utf8_text(pace) && out && cap > 4;
}

static int32_t solve_pair(const char *sig, const char *pace, uint8_t *out, int32_t cap) {
    char *first = call_solver("sig", sig);
    char *second = first ? call_solver("n", pace) : NULL;
    int32_t written = -1;
    if (first && second) written = write_pair(first, second, out, cap);
    else drop_cache();
    free(first);
    free(second);
    return written;
}

static int32_t run_unlock(const char *script, const char *sig, const char *pace, uint8_t *out, int32_t cap) {
    if (!ensure_api() || !load_solver(script)) return -1;
    return solve_pair(sig, pace, out, cap);
}

int32_t bym_jsc_unlock(const char *script, const char *sig, const char *pace, uint8_t *out, int32_t cap) {
    if (!valid_args(script, sig, pace, out, cap)) return -1;
    pthread_mutex_lock(&g_mu);
    int32_t written = run_unlock(script, sig, pace, out, cap);
    pthread_mutex_unlock(&g_mu);
    return written;
}
