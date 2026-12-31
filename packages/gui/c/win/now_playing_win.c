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

static const int32_t PLAYBACK_STATES[4] = { 2, 1, 3, 4 };
static const uint32_t BUTTON_KINDS[8] = { BYM_ORDER_PLAY, BYM_ORDER_PAUSE, 0, 0, 0, 0, BYM_ORDER_NEXT, BYM_ORDER_PREV };
static const uint32_t BUTTON_NEEDS[8] = { BYM_CAN_PLAY, BYM_CAN_PLAY, 0, 0, 0, 0, BYM_CAN_NEXT, BYM_CAN_PREV };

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

typedef struct {
    BymNowFacts facts;
    uint32_t tlen;
    uint32_t alen;
    uint32_t blen;
    uint8_t title[TEXT_CAP];
    uint8_t artist[TEXT_CAP];
    uint8_t album[TEXT_CAP];
} BymSnap;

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
    BymSnap snap;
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
    if (!args) return S_OK;
    if (FAILED(BYM_FN(args, 6, BymGetIntFn)(args, &button))) return S_OK;
    if (button >= 0 && button < 8 && BUTTON_NEEDS[button]) push_order(BUTTON_KINDS[button], BUTTON_NEEDS[button], 0);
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

static HSTRING empty_hstring(void) {
    HSTRING out = NULL;
    WindowsCreateString(L"", 0, &out);
    return out;
}

static wchar_t *wide_dup(const uint8_t *bytes, uint32_t len, int *out_len) {
    int wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)bytes, (int)len, NULL, 0);
    if (wlen <= 0) return NULL;
    wchar_t *wide = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, (size_t)wlen * sizeof(wchar_t));
    if (!wide) return NULL;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)bytes, (int)len, wide, wlen) != wlen) {
        HeapFree(GetProcessHeap(), 0, wide);
        return NULL;
    }
    *out_len = wlen;
    return wide;
}

static HSTRING text_hstring(const uint8_t *bytes, uint32_t len) {
    HSTRING out = NULL;
    int wlen = 0;
    if (!bytes || !len || len > TEXT_CAP) return empty_hstring();
    wchar_t *wide = wide_dup(bytes, len, &wlen);
    if (!wide) return empty_hstring();
    if (FAILED(WindowsCreateString(wide, (UINT32)wlen, &out))) out = empty_hstring();
    HeapFree(GetProcessHeap(), 0, wide);
    return out;
}

static void put_text(void *music, int slot, const uint8_t *bytes, uint32_t len) {
    HSTRING text = text_hstring(bytes, len);
    if (!text) return;
    BYM_FN(music, slot, BymPutTextFn)(music, text);
    WindowsDeleteString(text);
}

static void enable_buttons(void *smtc, uint32_t allows) {
    BYM_FN(smtc, 11, BymPutIntFn)(smtc, TRUE);
    BYM_FN(smtc, 15, BymPutIntFn)(smtc, FALSE);
    BYM_FN(smtc, 13, BymPutIntFn)(smtc, (allows & BYM_CAN_PLAY) != 0);
    BYM_FN(smtc, 17, BymPutIntFn)(smtc, (allows & BYM_CAN_PLAY) != 0);
    BYM_FN(smtc, 27, BymPutIntFn)(smtc, (allows & BYM_CAN_NEXT) != 0);
    BYM_FN(smtc, 25, BymPutIntFn)(smtc, (allows & BYM_CAN_PREV) != 0);
}

static void publish_music(const BymSnap *snap) {
    void *music = NULL;
    if (FAILED(BYM_FN(live_updater, 12, BymGetPtrFn)(live_updater, &music))) return;
    if (!music) return;
    put_text(music, 7, snap->title, snap->tlen);
    put_text(music, 11, snap->artist, snap->alen);
    void *music2 = NULL;
    if (SUCCEEDED(BYM_FN(music, 0, BymQIFn)(music, &bym_iid_music2, &music2)) && music2) {
        put_text(music2, 7, snap->album, snap->blen);
        BYM_FN(music2, 2, BymReleaseFn)(music2);
    }
    BYM_FN(music, 2, BymReleaseFn)(music);
}

static void publish_meta(const BymSnap *snap) {
    BYM_FN(live_updater, 7, BymPutIntFn)(live_updater, 1);
    publish_music(snap);
    BYM_FN(live_updater, 17, BymVoidFn)(live_updater);
}

static void publish_status(uint32_t state) {
    int32_t status = state < 4 ? PLAYBACK_STATES[state] : 2;
    BYM_FN(live_smtc, 7, BymPutIntFn)(live_smtc, status);
}

static void publish_timeline(const BymSnap *snap) {
    HSTRING cls = NULL;
    void *timeline = NULL;
    WindowsCreateString(L"Windows.Media.SystemMediaTransportControlsTimelineProperties", BYM_WSTRLEN(L"Windows.Media.SystemMediaTransportControlsTimelineProperties"), &cls);
    if (!cls) return;
    HRESULT hr = RoActivateInstance(cls, (IInspectable **)&timeline);
    WindowsDeleteString(cls);
    if (FAILED(hr) || !timeline) return;
    int64_t dur = (int64_t)(snap->facts.dur_ms * 10000ull);
    int64_t pos = (int64_t)(snap->facts.pos_ms * 10000ull);
    if (snap->facts.dur_ms && pos > dur) pos = dur;
    BYM_FN(timeline, 7, BymPutI64Fn)(timeline, 0);
    BYM_FN(timeline, 11, BymPutI64Fn)(timeline, 0);
    BYM_FN(timeline, 9, BymPutI64Fn)(timeline, dur);
    BYM_FN(timeline, 13, BymPutI64Fn)(timeline, dur);
    BYM_FN(timeline, 15, BymPutI64Fn)(timeline, pos);
    BYM_FN(live_smtc2, 12, BymUpdateTimelineFn)(live_smtc2, timeline);
    BYM_FN(timeline, 2, BymReleaseFn)(timeline);
}

static void apply_show(void) {
    BymSnap snap;
    if (!live_smtc || !live_updater) return;
    AcquireSRWLockShared(&desk.lock);
    snap = desk.snap;
    ReleaseSRWLockShared(&desk.lock);
    enable_buttons(live_smtc, snap.facts.allows);
    if (snap.facts.state == BYM_NOW_STOPPED) {
        publish_status(BYM_NOW_STOPPED);
        BYM_FN(live_updater, 16, BymVoidFn)(live_updater);
        BYM_FN(live_updater, 17, BymVoidFn)(live_updater);
        return;
    }
    publish_meta(&snap);
    publish_status(snap.facts.state);
    if (!live_smtc2) return;
    publish_timeline(&snap);
    if (snap.facts.state == BYM_NOW_PLAYING) BYM_FN(live_smtc2, 11, BymPutDoubleFn)(live_smtc2, 1.0);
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

static HWND create_media_window(void) {
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = smtc_wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"BloodymMediaWindow";
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return NULL;
    return CreateWindowExW(0, wc.lpszClassName, L"Bloodym", WS_OVERLAPPEDWINDOW, 0, 0, 1, 1, NULL, NULL, wc.hInstance, NULL);
}

static BOOL open_smtc(HWND hwnd) {
    HSTRING cls = NULL;
    void *interop = NULL;
    WindowsCreateString(L"Windows.Media.SystemMediaTransportControls", BYM_WSTRLEN(L"Windows.Media.SystemMediaTransportControls"), &cls);
    if (!cls) return FALSE;
    HRESULT hr = RoGetActivationFactory(cls, &bym_iid_interop, &interop);
    WindowsDeleteString(cls);
    if (FAILED(hr) || !interop) return FALSE;
    BYM_FN(interop, 6, BymGetForWindowFn)(interop, hwnd, &bym_iid_smtc, &live_smtc);
    BYM_FN(interop, 2, BymReleaseFn)(interop);
    if (!live_smtc) return FALSE;
    BYM_FN(live_smtc, 0, BymQIFn)(live_smtc, &bym_iid_smtc2, &live_smtc2);
    BYM_FN(live_smtc, 8, BymGetPtrFn)(live_smtc, &live_updater);
    BYM_FN(live_smtc, 32, BymAddEventFn)(live_smtc, &button_handler, &button_token);
    if (live_smtc2) BYM_FN(live_smtc2, 13, BymAddEventFn)(live_smtc2, &position_handler, &position_token);
    return live_updater != NULL;
}

static void close_smtc(void) {
    if (!live_smtc) return;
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

static void pump_messages(void) {
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

static DWORD WINAPI smtc_thread(void *arg) {
    (void)arg;
    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED))) {
        SetEvent(desk.ready);
        return 0;
    }
    HWND hwnd = create_media_window();
    BOOL live = hwnd && open_smtc(hwnd);
    AcquireSRWLockExclusive(&desk.lock);
    desk.hwnd = hwnd;
    desk.alive = live;
    ReleaseSRWLockExclusive(&desk.lock);
    SetEvent(desk.ready);
    if (live) pump_messages();
    close_smtc();
    if (hwnd) DestroyWindow(hwnd);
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

static size_t clamp_len(const uint8_t *bytes, size_t len) {
    if (!bytes) return 0;
    return len > TEXT_CAP ? TEXT_CAP : len;
}

static void store_text(uint8_t *dst, uint32_t *dst_len, const uint8_t *src, size_t len) {
    *dst_len = (uint32_t)len;
    if (len) memcpy(dst, src, len);
}

void bym_now_show(const uint8_t *title, size_t title_len, const uint8_t *artist, size_t artist_len,
                  const uint8_t *album, size_t album_len, const BymNowFacts *facts) {
    if (!facts) return;
    title_len = clamp_len(title, title_len);
    artist_len = clamp_len(artist, artist_len);
    album_len = clamp_len(album, album_len);
    AcquireSRWLockExclusive(&desk.lock);
    desk.snap.facts = *facts;
    desk.allows = facts->allows;
    store_text(desk.snap.title, &desk.snap.tlen, title, title_len);
    store_text(desk.snap.artist, &desk.snap.alen, artist, artist_len);
    store_text(desk.snap.album, &desk.snap.blen, album, album_len);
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
