#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <wincred.h>
#include <wincrypt.h>

#include <stdbool.h>

#define interface struct
#include "WebView2.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define TARGET L"Bloodym:youtube-music"
#define START_URL L"https://accounts.google.com/ServiceLogin?service=youtube&continue=https%3A%2F%2Fmusic.youtube.com%2F"
#define DONE_MESSAGE (WM_APP + 1)
#define CLOSE_MESSAGE (WM_APP + 2)
#define COOKIE_CAP 8192

static HWND g_hwnd;
static ICoreWebView2Controller *g_controller;
static ICoreWebView2 *g_webview;
static wchar_t g_cookie[COOKIE_CAP];
static bool g_found;
static bool g_failed;
static bool g_navigating;

static bool find_process(DWORD pid, PROCESSENTRY32W *out) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry;
    entry.dwSize = sizeof(entry);
    bool found = false;
    BOOL more = Process32FirstW(snap, &entry);
    while (more) {
        if (entry.th32ProcessID == pid) {
            *out = entry;
            found = true;
            break;
        }
        more = Process32NextW(snap, &entry);
    }
    CloseHandle(snap);
    return found;
}

static bool parent_is_gui(void) {
    PROCESSENTRY32W me;
    if (!find_process(GetCurrentProcessId(), &me)) return false;
    PROCESSENTRY32W parent;
    if (!find_process(me.th32ParentProcessID, &parent)) return false;
    return _wcsicmp(parent.szExeFile, L"bloodym-gui.exe") == 0;
}

static bool vault_save(const wchar_t *cookie) {
    int bytes = WideCharToMultiByte(CP_UTF8, 0, cookie, -1, NULL, 0, NULL, NULL);
    if (bytes <= 1) return false;
    char *blob = (char *)malloc((size_t)bytes);
    if (!blob) return false;
    WideCharToMultiByte(CP_UTF8, 0, cookie, -1, blob, bytes, NULL, NULL);
    CREDENTIALW cred;
    memset(&cred, 0, sizeof(cred));
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = (LPWSTR)TARGET;
    cred.CredentialBlobSize = (DWORD)(bytes - 1);
    cred.CredentialBlob = (LPBYTE)blob;
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    cred.Comment = (LPWSTR)L"Bloodym YouTube Music session";
    BOOL ok = CredWriteW(&cred, 0);
    SecureZeroMemory(blob, (size_t)bytes);
    free(blob);
    return ok != 0;
}

static bool vault_load(wchar_t *out, size_t cap) {
    PCREDENTIALW cred = NULL;
    if (!CredReadW(TARGET, CRED_TYPE_GENERIC, 0, &cred)) return false;
    int chars = MultiByteToWideChar(CP_UTF8, 0, (const char *)cred->CredentialBlob, (int)cred->CredentialBlobSize, out, (int)cap - 1);
    CredFree(cred);
    if (chars <= 0) return false;
    out[chars] = L'\0';
    return true;
}

static bool vault_clear(void) {
    if (!CredDeleteW(TARGET, CRED_TYPE_GENERIC, 0)) {
        DWORD err = GetLastError();
        if (err != ERROR_NOT_FOUND) return false;
    }
    PCREDENTIALW cred = NULL;
    if (CredReadW(TARGET, CRED_TYPE_GENERIC, 0, &cred)) {
        CredFree(cred);
        return false;
    }
    return true;
}

static void finish(void) {
    if (g_hwnd) PostMessageW(g_hwnd, DONE_MESSAGE, 0, 0);
}

typedef struct {
    ICoreWebView2GetCookiesCompletedHandlerVtbl *lpVtbl;
    LONG ref;
} CookieHandler;

static HRESULT STDMETHODCALLTYPE cookie_qi(ICoreWebView2GetCookiesCompletedHandler *iface, REFIID riid, void **ppv) {
    CookieHandler *This = (CookieHandler *)iface;
    if (riid == &IID_IUnknown || riid == &IID_ICoreWebView2GetCookiesCompletedHandler) {
        *ppv = This;
        iface->lpVtbl->AddRef(iface);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE cookie_addref(ICoreWebView2GetCookiesCompletedHandler *iface) {
    CookieHandler *This = (CookieHandler *)iface;
    return (ULONG)InterlockedIncrement(&This->ref);
}
static ULONG STDMETHODCALLTYPE cookie_release(ICoreWebView2GetCookiesCompletedHandler *iface) {
    CookieHandler *This = (CookieHandler *)iface;
    LONG n = InterlockedDecrement(&This->ref);
    if (n == 0) free(This);
    return (ULONG)n;
}
static void append_pair(const wchar_t *name, const wchar_t *value, size_t *used) {
    size_t nlen = wcslen(name);
    size_t vlen = wcslen(value);
    if (*used + nlen + vlen + 3 >= COOKIE_CAP) return;
    if (*used > 0) {
        g_cookie[(*used)++] = L';';
        g_cookie[(*used)++] = L' ';
    }
    wcscpy(g_cookie + *used, name);
    *used += nlen;
    g_cookie[(*used)++] = L'=';
    wcscpy(g_cookie + *used, value);
    *used += vlen;
    g_cookie[*used] = L'\0';
}

static bool take_cookie(ICoreWebView2CookieList *list, UINT i, size_t *used) {
    ICoreWebView2Cookie *cookie = NULL;
    if (FAILED(list->lpVtbl->GetValueAtIndex(list, i, &cookie)) || !cookie) return false;
    LPWSTR name = NULL;
    LPWSTR value = NULL;
    cookie->lpVtbl->get_Name(cookie, &name);
    cookie->lpVtbl->get_Value(cookie, &value);
    bool sapisid = false;
    if (name && value) {
        sapisid = wcscmp(name, L"SAPISID") == 0;
        append_pair(name, value, used);
    }
    CoTaskMemFree(name);
    CoTaskMemFree(value);
    cookie->lpVtbl->Release(cookie);
    return sapisid;
}

static bool scan_cookies(ICoreWebView2CookieList *list) {
    UINT count = 0;
    list->lpVtbl->get_Count(list, &count);
    bool has_sapisid = false;
    size_t used = 0;
    g_cookie[0] = L'\0';
    for (UINT i = 0; i < count; i++) {
        if (take_cookie(list, i, &used)) has_sapisid = true;
    }
    return has_sapisid;
}

static HRESULT STDMETHODCALLTYPE cookie_invoke(ICoreWebView2GetCookiesCompletedHandler *iface, HRESULT result, ICoreWebView2CookieList *list) {
    (void)iface;
    if (FAILED(result) || !list) g_failed = true;
    else if (scan_cookies(list)) g_found = true;
    finish();
    return S_OK;
}

static ICoreWebView2GetCookiesCompletedHandlerVtbl g_cookie_vtbl = {
    cookie_qi, cookie_addref, cookie_release, cookie_invoke,
};

static ICoreWebView2CookieManager *cookie_manager(ICoreWebView2 *webview) {
    ICoreWebView2_2 *web2 = NULL;
    if (FAILED(webview->lpVtbl->QueryInterface(webview, &IID_ICoreWebView2_2, (void **)&web2)) || !web2) return NULL;
    ICoreWebView2CookieManager *manager = NULL;
    HRESULT hr = web2->lpVtbl->get_CookieManager(web2, &manager);
    web2->lpVtbl->Release(web2);
    if (FAILED(hr) || !manager) return NULL;
    return manager;
}

static HRESULT ask_cookies(ICoreWebView2 *webview) {
    ICoreWebView2CookieManager *manager = cookie_manager(webview);
    if (!manager) return E_FAIL;
    CookieHandler *handler = (CookieHandler *)calloc(1, sizeof(CookieHandler));
    if (!handler) { manager->lpVtbl->Release(manager); return E_OUTOFMEMORY; }
    handler->lpVtbl = &g_cookie_vtbl;
    handler->ref = 1;
    HRESULT hr = manager->lpVtbl->GetCookies(manager, L"https://music.youtube.com/", (ICoreWebView2GetCookiesCompletedHandler *)handler);
    manager->lpVtbl->Release(manager);
    if (FAILED(hr)) handler->lpVtbl->Release((ICoreWebView2GetCookiesCompletedHandler *)handler);
    return hr;
}

typedef struct {
    ICoreWebView2NavigationCompletedEventHandlerVtbl *lpVtbl;
    LONG ref;
} NavHandler;

static HRESULT STDMETHODCALLTYPE nav_qi(ICoreWebView2NavigationCompletedEventHandler *iface, REFIID riid, void **ppv) {
    NavHandler *This = (NavHandler *)iface;
    if (riid == &IID_IUnknown || riid == &IID_ICoreWebView2NavigationCompletedEventHandler) {
        *ppv = This;
        iface->lpVtbl->AddRef(iface);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE nav_addref(ICoreWebView2NavigationCompletedEventHandler *iface) {
    NavHandler *This = (NavHandler *)iface;
    return (ULONG)InterlockedIncrement(&This->ref);
}
static ULONG STDMETHODCALLTYPE nav_release(ICoreWebView2NavigationCompletedEventHandler *iface) {
    NavHandler *This = (NavHandler *)iface;
    LONG n = InterlockedDecrement(&This->ref);
    if (n == 0) free(This);
    return (ULONG)n;
}
static bool arrived_on_music(ICoreWebView2 *sender, ICoreWebView2NavigationCompletedEventArgs *args) {
    BOOL success = FALSE;
    args->lpVtbl->get_IsSuccess(args, &success);
    LPWSTR uri = NULL;
    if (FAILED(sender->lpVtbl->get_Source(sender, &uri)) || !uri) return false;
    bool on_music = wcsstr(uri, L"music.youtube.com") != NULL;
    CoTaskMemFree(uri);
    return on_music && success != 0;
}

static HRESULT STDMETHODCALLTYPE nav_invoke(ICoreWebView2NavigationCompletedEventHandler *iface, ICoreWebView2 *sender, ICoreWebView2NavigationCompletedEventArgs *args) {
    (void)iface;
    if (g_found || g_failed || g_navigating) return S_OK;
    if (!arrived_on_music(sender, args)) return S_OK;
    g_navigating = true;
    if (FAILED(ask_cookies(sender))) {
        g_navigating = false;
        g_failed = true;
        finish();
    }
    return S_OK;
}

static ICoreWebView2NavigationCompletedEventHandlerVtbl g_nav_vtbl = {
    nav_qi, nav_addref, nav_release, nav_invoke,
};

typedef struct {
    ICoreWebView2CreateCoreWebView2ControllerCompletedHandlerVtbl *lpVtbl;
    LONG ref;
} ControllerHandler;

static HRESULT STDMETHODCALLTYPE controller_qi(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *iface, REFIID riid, void **ppv) {
    ControllerHandler *This = (ControllerHandler *)iface;
    if (riid == &IID_IUnknown || riid == &IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler) {
        *ppv = This;
        iface->lpVtbl->AddRef(iface);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE controller_addref(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *iface) {
    ControllerHandler *This = (ControllerHandler *)iface;
    return (ULONG)InterlockedIncrement(&This->ref);
}
static ULONG STDMETHODCALLTYPE controller_release(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *iface) {
    ControllerHandler *This = (ControllerHandler *)iface;
    LONG n = InterlockedDecrement(&This->ref);
    if (n == 0) free(This);
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE controller_invoke(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *iface, HRESULT result, ICoreWebView2Controller *controller) {
    (void)iface;
    if (FAILED(result) || !controller) {
        g_failed = true;
        finish();
        return S_OK;
    }
    g_controller = controller;
    controller->lpVtbl->AddRef(controller);
    RECT bounds;
    GetClientRect(g_hwnd, &bounds);
    controller->lpVtbl->put_Bounds(controller, bounds);
    controller->lpVtbl->put_IsVisible(controller, TRUE);
    if (FAILED(controller->lpVtbl->get_CoreWebView2(controller, &g_webview)) || !g_webview) {
        g_failed = true;
        finish();
        return S_OK;
    }
    NavHandler *nav = (NavHandler *)calloc(1, sizeof(NavHandler));
    if (nav) {
        nav->lpVtbl = &g_nav_vtbl;
        nav->ref = 1;
        EventRegistrationToken token;
        g_webview->lpVtbl->add_NavigationCompleted(g_webview, (ICoreWebView2NavigationCompletedEventHandler *)nav, &token);
        nav->lpVtbl->Release((ICoreWebView2NavigationCompletedEventHandler *)nav);
    }
    g_webview->lpVtbl->Navigate(g_webview, START_URL);
    return S_OK;
}

static ICoreWebView2CreateCoreWebView2ControllerCompletedHandlerVtbl g_controller_vtbl = {
    controller_qi, controller_addref, controller_release, controller_invoke,
};

typedef struct {
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandlerVtbl *lpVtbl;
    LONG ref;
} EnvHandler;

static HRESULT STDMETHODCALLTYPE env_qi(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *iface, REFIID riid, void **ppv) {
    EnvHandler *This = (EnvHandler *)iface;
    if (riid == &IID_IUnknown || riid == &IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler) {
        *ppv = This;
        iface->lpVtbl->AddRef(iface);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE env_addref(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *iface) {
    EnvHandler *This = (EnvHandler *)iface;
    return (ULONG)InterlockedIncrement(&This->ref);
}
static ULONG STDMETHODCALLTYPE env_release(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *iface) {
    EnvHandler *This = (EnvHandler *)iface;
    LONG n = InterlockedDecrement(&This->ref);
    if (n == 0) free(This);
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE env_invoke(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *iface, HRESULT result, ICoreWebView2Environment *env) {
    (void)iface;
    if (FAILED(result) || !env) {
        g_failed = true;
        finish();
        return S_OK;
    }
    ControllerHandler *handler = (ControllerHandler *)calloc(1, sizeof(ControllerHandler));
    if (!handler) {
        g_failed = true;
        finish();
        return S_OK;
    }
    handler->lpVtbl = &g_controller_vtbl;
    handler->ref = 1;
    HRESULT hr = env->lpVtbl->CreateCoreWebView2Controller(env, g_hwnd, (ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *)handler);
    if (FAILED(hr)) {
        handler->lpVtbl->Release((ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *)handler);
        g_failed = true;
        finish();
    }
    return S_OK;
}

static ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandlerVtbl g_env_vtbl = {
    env_qi, env_addref, env_release, env_invoke,
};

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_SIZE:
            if (g_controller) {
                RECT bounds;
                GetClientRect(hwnd, &bounds);
                g_controller->lpVtbl->put_Bounds(g_controller, bounds);
            }
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        case DONE_MESSAGE:
            DestroyWindow(hwnd);
            return 0;
        case CLOSE_MESSAGE:
            DestroyWindow(hwnd);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

static HWND create_signin_window(void) {
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = window_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"BloodymSignIn";
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&wc);
    return CreateWindowExW(0, wc.lpszClassName, L"Sign in to YouTube Music", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           CW_USEDEFAULT, CW_USEDEFAULT, 560, 760, NULL, NULL, wc.hInstance, NULL);
}

static bool start_webview(HWND hwnd) {
    wchar_t temp[MAX_PATH * 2];
    DWORD n = GetTempPathW(MAX_PATH, temp);
    wchar_t data[MAX_PATH * 2];
    swprintf(data, MAX_PATH * 2, L"%lsbloodym-webview2-%lu", n > 0 ? temp : L".\\", (unsigned long)GetCurrentProcessId());
    EnvHandler *handler = (EnvHandler *)calloc(1, sizeof(EnvHandler));
    if (!handler) return false;
    handler->lpVtbl = &g_env_vtbl;
    handler->ref = 1;
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(NULL, data, NULL, (ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *)handler);
    if (SUCCEEDED(hr)) return true;
    handler->lpVtbl->Release((ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *)handler);
    return false;
}

static void release_webview(void) {
    if (g_webview) g_webview->lpVtbl->Release(g_webview);
    if (g_controller) g_controller->lpVtbl->Release(g_controller);
    g_webview = NULL;
    g_controller = NULL;
    g_hwnd = NULL;
}

static bool ask_google(void) {
    g_hwnd = create_signin_window();
    if (!g_hwnd) return false;
    if (!start_webview(g_hwnd)) {
        DestroyWindow(g_hwnd);
        g_hwnd = NULL;
        return false;
    }
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    release_webview();
    return g_found;
}

static int hand_over(const wchar_t *cookie) {
    if (!cookie || !cookie[0]) return 1;
    char out[COOKIE_CAP * 3];
    int n = WideCharToMultiByte(CP_UTF8, 0, cookie, -1, out, sizeof(out) - 1, NULL, NULL);
    if (n <= 1) return 1;
    fputs(out, stdout);
    fputc('\n', stdout);
    fflush(stdout);
    return 0;
}

static int do_session(void) {
    wchar_t cookie[COOKIE_CAP];
    if (!vault_load(cookie, COOKIE_CAP)) return 1;
    return hand_over(cookie);
}

static int do_signin(void) {
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    wchar_t cookie[COOKIE_CAP];
    bool ok = ask_google();
    if (ok) {
        wcscpy(cookie, g_cookie);
        if (!vault_save(cookie)) fputs("the credential vault did not keep the session\n", stderr);
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return ok ? hand_over(cookie) : 1;
}

static int dispatch(const char *verb) {
    if (strcmp(verb, "session") == 0) return do_session();
    if (strcmp(verb, "signout") == 0) return vault_clear() ? 0 : 1;
    if (strcmp(verb, "signin") == 0) return do_signin();
    return 2;
}

int main(int argc, char **argv) {
    if (argc != 2 || !parent_is_gui()) {
        fputs("bloodym-signin is started by bloodym-gui\n", stderr);
        return 2;
    }
    return dispatch(argv[1]);
}
