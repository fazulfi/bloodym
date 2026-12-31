#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <roapi.h>
#include <winstring.h>
#include <stdint.h>
#include <string.h>
#include "now_playing.h"

enum { ORDERS_KEPT = 16, TEXT_CAP = 512 };
#define BYM_WSTRLEN(s) ((UINT32)(sizeof(s) / sizeof((s)[0]) - 1))
#define BYM_VT(obj) (*(void ***)(obj))
#define BYM_FN(obj, slot, type) ((type)BYM_VT(obj)[slot])

static const GUID bym_iid_interop = { 0xddb0472d, 0xc911, 0x4a1f, { 0x86, 0xd9, 0xdc, 0x3d, 0x71, 0xa9, 0x5f, 0x5a } };
static const GUID bym_iid_smtc = { 0x99fa3ff4, 0x1742, 0x42a6, { 0x90, 0x2e, 0x08, 0x7d, 0x41, 0xf9, 0x65, 0xec } };
static const GUID bym_iid_smtc2 = { 0xea98d2f6, 0x7f3c, 0x4af2, { 0xa5, 0x86, 0x72, 0x88, 0x98, 0x08, 0xef, 0xb1 } };
static const GUID bym_iid_music2 = { 0x00368462, 0x97d3, 0x44b9, { 0xb0, 0x0f, 0x00, 0x8a, 0xfc, 0xef, 0xaf, 0x18 } };

typedef HRESULT (STDMETHODCALLTYPE *BymQIFn)(void *, const GUID *, void **);
typedef ULONG (STDMETHODCALLTYPE *BymReleaseFn)(void *);
typedef HRESULT (STDMETHODCALLTYPE *BymGetForWindowFn)(void *, HWND, const GUID *, void **);
typedef HRESULT (STDMETHODCALLTYPE *BymPutIntFn)(void *, int32_t);
typedef HRESULT (STDMETHODCALLTYPE *BymGetIntFn)(void *, int32_t *);
typedef HRESULT (STDMETHODCALLTYPE *BymPutI64Fn)(void *, int64_t);
typedef HRESULT (STDMETHODCALLTYPE *BymGetI64Fn)(void *, int64_t *);
typedef HRESULT (STDMETHODCALLTYPE *BymPutDoubleFn)(void *, double);
typedef HRESULT (STDMETHODCALLTYPE *BymPutTextFn)(void *, HSTRING);
typedef HRESULT (STDMETHODCALLTYPE *BymGetPtrFn)(void *, void **);
typedef HRESULT (STDMETHODCALLTYPE *BymVoidFn)(void *);
typedef HRESULT (STDMETHODCALLTYPE *BymAddEventFn)(void *, void *, int64_t *);
typedef HRESULT (STDMETHODCALLTYPE *BymRemoveEventFn)(void *, int64_t);
typedef HRESULT (STDMETHODCALLTYPE *BymUpdateTimelineFn)(void *, void *);

typedef struct {
    void **vtbl;
    LONG ref;
} BymHandler;

static struct {
    SRWLOCK lock;
    BymNowOrder orders[ORDERS_KEPT];
    uint32_t count;
    uint32_t allows;
    int32_t wake_fd;
    HWND hwnd;
    HANDLE thread;
    HANDLE ready;
    BOOL alive;
    BymNowFacts facts;
    uint32_t tlen;
    uint32_t alen;
    uint32_t blen;
    uint8_t title[TEXT_CAP];
    uint8_t artist[TEXT_CAP];
    uint8_t album[TEXT_CAP];
} desk = { .wake_fd = -1 };

static void *live_smtc;
static void *live_smtc2;
static void *live_updater;
static int64_t button_token;
static int64_t position_token;

static HRESULT STDMETHODCALLTYPE handler_qi(void *self, const GUID *iid, void **out) {
    (void)iid;
    if (!out) return E_POINTER;
    *out = self;
    InterlockedIncrement(&((BymHandler *)self)->ref);
    return S_OK;
}

static ULONG STDMETHODCALLTYPE handler_addref(void *self) {
    return (ULONG)InterlockedIncrement(&((BymHandler *)self)->ref);
}

static ULONG STDMETHODCALLTYPE handler_release(void *self) {
    LONG left = InterlockedDecrement(&((BymHandler *)self)->ref);
    return left > 0 ? (ULONG)left : 0u;
}

static BOOL push_order(uint32_t kind, uint32_t needs, uint64_t pos_ms) {
    BOOL taken = FALSE;
    AcquireSRWLockExclusive(&desk.lock);
    if ((desk.allows & needs) != 0 && desk.count < ORDERS_KEPT) {
        desk.orders[desk.count].pos_ms = pos_ms;
        desk.orders[desk.count].kind = kind;
        desk.orders[desk.count].spare = 0;
        desk.count += 1;
        taken = TRUE;
    }
    ReleaseSRWLockExclusive(&desk.lock);
    return taken;
}

static HRESULT STDMETHODCALLTYPE button_invoke(void *self, void *sender, void *args) {
    (void)self;
    (void)sender;
    int32_t button = -1;
    if (args && SUCCEEDED(BYM_FN(args, 6, BymGetIntFn)(args, &button))) {
        if (button == 0) push_order(BYM_ORDER_PLAY, BYM_CAN_PLAY, 0);
        else if (button == 1) push_order(BYM_ORDER_PAUSE, BYM_CAN_PLAY, 0);
        else if (button == 6) push_order(BYM_ORDER_NEXT, BYM_CAN_NEXT, 0);
        else if (button == 7) push_order(BYM_ORDER_PREV, BYM_CAN_PREV, 0);
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE position_invoke(void *self, void *sender, void *args) {
    (void)self;
    (void)sender;
    int64_t ticks = 0;
    if (args && SUCCEEDED(BYM_FN(args, 6, BymGetI64Fn)(args, &ticks)) && ticks >= 0) {
        push_order(BYM_ORDER_SEEK, BYM_CAN_SEEK, (uint64_t)(ticks / 10000));
    }
    return S_OK;
}

static void *const button_vtbl[4] = { (void *)handler_qi, (void *)handler_addref, (void *)handler_release, (void *)button_invoke };
static void *const position_vtbl[4] = { (void *)handler_qi, (void *)handler_addref, (void *)handler_release, (void *)position_invoke };
static BymHandler button_handler = { .vtbl = (void **)button_vtbl, .ref = 1 };
static BymHandler position_handler = { .vtbl = (void **)position_vtbl, .ref = 1 };

static HSTRING text_hstring(const uint8_t *bytes, uint32_t len) {
    HSTRING out = NULL;
    if (!len || len > TEXT_CAP) {
        WindowsCreateString(L"", 0, &out);
        return out;
    }
    int wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)bytes, (int)len, NULL, 0);
    if (wlen <= 0) {
        WindowsCreateString(L"", 0, &out);
        return out;
    }
    wchar_t *wide = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, (size_t)wlen * sizeof(wchar_t));
    if (!wide) return NULL;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)bytes, (int)len, wide, wlen) == wlen) {
        if (FAILED(WindowsCreateString(wide, (UINT32)wlen, &out))) out = NULL;
    }
    HeapFree(GetProcessHeap(), 0, wide);
    return out;
}

static void apply_show(void) {
    if (!live_smtc || !live_updater) return;
    BymNowFacts f;
    uint8_t title[TEXT_CAP];
    uint8_t artist[TEXT_CAP];
    uint8_t album[TEXT_CAP];
    uint32_t tl;
    uint32_t al;
    uint32_t bl;
    AcquireSRWLockShared(&desk.lock);
    f = desk.facts;
    tl = desk.tlen;
    al = desk.alen;
    bl = desk.blen;
    if (tl) memcpy(title, desk.title, tl);
    if (al) memcpy(artist, desk.artist, al);
    if (bl) memcpy(album, desk.album, bl);
    ReleaseSRWLockShared(&desk.lock);

    BYM_FN(live_smtc, 11, BymPutIntFn)(live_smtc, TRUE);
    BYM_FN(live_smtc, 15, BymPutIntFn)(live_smtc, FALSE);
    BYM_FN(live_smtc, 13, BymPutIntFn)(live_smtc, (f.allows & BYM_CAN_PLAY) != 0);
    BYM_FN(live_smtc, 17, BymPutIntFn)(live_smtc, (f.allows & BYM_CAN_PLAY) != 0);
    BYM_FN(live_smtc, 27, BymPutIntFn)(live_smtc, (f.allows & BYM_CAN_NEXT) != 0);
    BYM_FN(live_smtc, 25, BymPutIntFn)(live_smtc, (f.allows & BYM_CAN_PREV) != 0);
    if (f.state == BYM_NOW_STOPPED) {
        BYM_FN(live_smtc, 7, BymPutIntFn)(live_smtc, 2);
        BYM_FN(live_updater, 16, BymVoidFn)(live_updater);
        BYM_FN(live_updater, 17, BymVoidFn)(live_updater);
        return;
    }
    BYM_FN(live_updater, 7, BymPutIntFn)(live_updater, 1);
    void *music = NULL;
    if (SUCCEEDED(BYM_FN(live_updater, 12, BymGetPtrFn)(live_updater, &music)) && music) {
        HSTRING text;
        text = text_hstring(title, tl);
        if (text) {
            BYM_FN(music, 7, BymPutTextFn)(music, text);
            WindowsDeleteString(text);
        }
        text = text_hstring(artist, al);
        if (text) {
            BYM_FN(music, 11, BymPutTextFn)(music, text);
            WindowsDeleteString(text);
        }
        void *music2 = NULL;
        if (SUCCEEDED(BYM_FN(music, 0, BymQIFn)(music, &bym_iid_music2, &music2)) && music2) {
            text = text_hstring(album, bl);
            if (text) {
                BYM_FN(music2, 7, BymPutTextFn)(music2, text);
                WindowsDeleteString(text);
            }
            BYM_FN(music2, 2, BymReleaseFn)(music2);
        }
        BYM_FN(music, 2, BymReleaseFn)(music);
    }
    BYM_FN(live_updater, 17, BymVoidFn)(live_updater);
    int32_t status = 2;
    if (f.state == BYM_NOW_WAITING) status = 1;
    else if (f.state == BYM_NOW_PLAYING) status = 3;
    else if (f.state == BYM_NOW_PAUSED) status = 4;
    BYM_FN(live_smtc, 7, BymPutIntFn)(live_smtc, status);
    if (live_smtc2) {
        HSTRING cls = NULL;
        WindowsCreateString(L"Windows.Media.SystemMediaTransportControlsTimelineProperties", BYM_WSTRLEN(L"Windows.Media.SystemMediaTransportControlsTimelineProperties"), &cls);
        void *timeline = NULL;
        if (cls && SUCCEEDED(RoActivateInstance(cls, (IInspectable **)&timeline)) && timeline) {
            int64_t dur = (int64_t)(f.dur_ms * 10000ull);
            int64_t pos = (int64_t)(f.pos_ms * 10000ull);
            if (f.dur_ms && pos > dur) pos = dur;
            BYM_FN(timeline, 7, BymPutI64Fn)(timeline, 0);
            BYM_FN(timeline, 11, BymPutI64Fn)(timeline, 0);
            BYM_FN(timeline, 9, BymPutI64Fn)(timeline, dur);
            BYM_FN(timeline, 13, BymPutI64Fn)(timeline, dur);
            BYM_FN(timeline, 15, BymPutI64Fn)(timeline, pos);
            BYM_FN(live_smtc2, 12, BymUpdateTimelineFn)(live_smtc2, timeline);
            BYM_FN(timeline, 2, BymReleaseFn)(timeline);
        }
        if (cls) WindowsDeleteString(cls);
        if (f.state == BYM_NOW_PLAYING) BYM_FN(live_smtc2, 11, BymPutDoubleFn)(live_smtc2, 1.0);
    }
}

static LRESULT CALLBACK smtc_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    (void)wp;
    (void)lp;
    if (msg == WM_APP + 1) {
        apply_show();
        return 0;
    }
    if (msg == WM_APP + 2) {
        DestroyWindow(hwnd);
        return 0;
    }
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static DWORD WINAPI smtc_thread(void *arg) {
    (void)arg;
    HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
    if (FAILED(hr)) {
        SetEvent(desk.ready);
        return 0;
    }
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = smtc_wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"BloodymMediaWindow";
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        RoUninitialize();
        SetEvent(desk.ready);
        return 0;
    }
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Bloodym", WS_OVERLAPPEDWINDOW, 0, 0, 1, 1, NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) {
        RoUninitialize();
        SetEvent(desk.ready);
        return 0;
    }
    HSTRING cls = NULL;
    WindowsCreateString(L"Windows.Media.SystemMediaTransportControls", BYM_WSTRLEN(L"Windows.Media.SystemMediaTransportControls"), &cls);
    void *interop = NULL;
    if (cls && SUCCEEDED(RoGetActivationFactory(cls, &bym_iid_interop, &interop)) && interop) {
        BYM_FN(interop, 6, BymGetForWindowFn)(interop, hwnd, &bym_iid_smtc, &live_smtc);
        BYM_FN(interop, 2, BymReleaseFn)(interop);
    }
    if (cls) WindowsDeleteString(cls);
    if (live_smtc) {
        BYM_FN(live_smtc, 0, BymQIFn)(live_smtc, &bym_iid_smtc2, &live_smtc2);
        BYM_FN(live_smtc, 8, BymGetPtrFn)(live_smtc, &live_updater);
        BYM_FN(live_smtc, 32, BymAddEventFn)(live_smtc, &button_handler, &button_token);
        if (live_smtc2) BYM_FN(live_smtc2, 13, BymAddEventFn)(live_smtc2, &position_handler, &position_token);
    }
    BOOL live = live_smtc != NULL && live_updater != NULL;
    AcquireSRWLockExclusive(&desk.lock);
    desk.hwnd = hwnd;
    desk.alive = live;
    ReleaseSRWLockExclusive(&desk.lock);
    SetEvent(desk.ready);
    if (live) {
        MSG msg;
        while (GetMessageW(&msg, NULL, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (live_smtc) {
        if (button_token) BYM_FN(live_smtc, 33, BymRemoveEventFn)(live_smtc, button_token);
        if (live_smtc2) {
            if (position_token) BYM_FN(live_smtc2, 14, BymRemoveEventFn)(live_smtc2, position_token);
            BYM_FN(live_smtc2, 2, BymReleaseFn)(live_smtc2);
            live_smtc2 = NULL;
        }
        if (live_updater) {
            BYM_FN(live_updater, 16, BymVoidFn)(live_updater);
            BYM_FN(live_updater, 17, BymVoidFn)(live_updater);
            BYM_FN(live_updater, 2, BymReleaseFn)(live_updater);
            live_updater = NULL;
        }
        BYM_FN(live_smtc, 2, BymReleaseFn)(live_smtc);
        live_smtc = NULL;
    }
    DestroyWindow(hwnd);
    RoUninitialize();
    return 0;
}

int32_t bym_now_open(int32_t wake_fd) {
    bym_now_close();
    AcquireSRWLockExclusive(&desk.lock);
    desk.wake_fd = wake_fd;
    desk.count = 0;
    desk.allows = 0;
    desk.alive = FALSE;
    desk.hwnd = NULL;
    ReleaseSRWLockExclusive(&desk.lock);
    desk.ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!desk.ready) return 0;
    desk.thread = CreateThread(NULL, 0, smtc_thread, NULL, 0, NULL);
    if (!desk.thread) {
        CloseHandle(desk.ready);
        desk.ready = NULL;
        return 0;
    }
    WaitForSingleObject(desk.ready, 5000);
    CloseHandle(desk.ready);
    desk.ready = NULL;
    if (!desk.alive) {
        WaitForSingleObject(desk.thread, 5000);
        CloseHandle(desk.thread);
        desk.thread = NULL;
        return 0;
    }
    return 1;
}

void bym_now_close(void) {
    HANDLE thread;
    HWND hwnd;
    AcquireSRWLockExclusive(&desk.lock);
    thread = desk.thread;
    hwnd = desk.hwnd;
    desk.thread = NULL;
    desk.hwnd = NULL;
    desk.alive = FALSE;
    desk.wake_fd = -1;
    desk.count = 0;
    desk.allows = 0;
    ReleaseSRWLockExclusive(&desk.lock);
    if (hwnd) PostMessageW(hwnd, WM_APP + 2, 0, 0);
    if (thread) {
        WaitForSingleObject(thread, 5000);
        CloseHandle(thread);
    }
}

void bym_now_show(const uint8_t *title, size_t title_len, const uint8_t *artist, size_t artist_len,
                  const uint8_t *album, size_t album_len, const BymNowFacts *facts) {
    if (!facts) return;
    if (!title) title_len = 0;
    if (!artist) artist_len = 0;
    if (!album) album_len = 0;
    if (title_len > TEXT_CAP) title_len = TEXT_CAP;
    if (artist_len > TEXT_CAP) artist_len = TEXT_CAP;
    if (album_len > TEXT_CAP) album_len = TEXT_CAP;
    AcquireSRWLockExclusive(&desk.lock);
    desk.facts = *facts;
    desk.allows = facts->allows;
    desk.tlen = (uint32_t)title_len;
    desk.alen = (uint32_t)artist_len;
    desk.blen = (uint32_t)album_len;
    if (title_len) memcpy(desk.title, title, title_len);
    if (artist_len) memcpy(desk.artist, artist, artist_len);
    if (album_len) memcpy(desk.album, album, album_len);
    HWND hwnd = desk.hwnd;
    ReleaseSRWLockExclusive(&desk.lock);
    if (hwnd) PostMessageW(hwnd, WM_APP + 1, 0, 0);
}

void bym_now_art(const uint8_t *rgba, size_t len, uint32_t side) {
    (void)rgba;
    (void)len;
    (void)side;
}

int32_t bym_now_take(BymNowOrder *out) {
    if (!out) return 0;
    int32_t any = 0;
    AcquireSRWLockExclusive(&desk.lock);
    if (desk.count > 0) {
        *out = desk.orders[0];
        desk.count -= 1;
        if (desk.count > 0) memmove(desk.orders, desk.orders + 1, (size_t)desk.count * sizeof(BymNowOrder));
        any = 1;
    }
    ReleaseSRWLockExclusive(&desk.lock);
    return any;
}
