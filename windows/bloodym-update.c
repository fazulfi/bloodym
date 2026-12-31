#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <winhttp.h>

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FEED_HOST L"api.github.com"
#define FEED_PATH L"/repos/gusquadri/bloodym/releases/latest"
#define RELEASE_PAGE L"https://github.com/gusquadri/bloodym/releases/latest"
#define ASSET_NAME "Bloodym-setup-win64.exe"
#define MAX_FEED (1024 * 1024)

#ifndef VERSION
#define VERSION "0"
#endif

static size_t trim_tail(char *buf, size_t got) {
    while (got > 0 && (buf[got - 1] == '\n' || buf[got - 1] == '\r' || buf[got - 1] == ' ')) got--;
    return got;
}

static bool read_version_file(const wchar_t *path, char *out, size_t cap) {
    FILE *f = _wfopen(path, L"rb");
    if (!f) return false;
    char buf[64];
    size_t got = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    got = trim_tail(buf, got);
    if (got == 0 || got >= cap) return false;
    memcpy(out, buf, got);
    out[got] = '\0';
    return true;
}

static bool read_beside_exe(const wchar_t *dir, char *out, size_t cap) {
    wchar_t path[MAX_PATH * 2];
    swprintf(path, MAX_PATH * 2, L"%ls\\version", dir);
    if (read_version_file(path, out, cap)) return true;
    swprintf(path, MAX_PATH * 2, L"%ls\\..\\version", dir);
    return read_version_file(path, out, cap);
}

static bool exe_dir(wchar_t *dir) {
    DWORD n = GetModuleFileNameW(NULL, dir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (!slash) return false;
    *slash = L'\0';
    return true;
}

static bool load_version(char *out, size_t cap) {
    wchar_t dir[MAX_PATH * 2];
    if (exe_dir(dir) && read_beside_exe(dir, out, cap)) return true;
    if (strlen(VERSION) == 0 || strcmp(VERSION, "0") == 0) return false;
    snprintf(out, cap, "%s", VERSION);
    return true;
}

static bool parse_part(const char **pp, int *out) {
    const char *p = *pp;
    int value = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9') {
        value = value * 10 + (*p - '0');
        digits++;
        if (digits > 6 || value > 999999) return false;
        p++;
    }
    if (digits == 0) return false;
    *out = value;
    *pp = p;
    return true;
}

static bool parse_numbers(const char *text, int out[4]) {
    int scratch = 0;
    int part = 0;
    const char *p = text;
    out[0] = 0;
    out[1] = 0;
    out[2] = 0;
    out[3] = 0;
    for (;;) {
        int *slot = part < 4 ? &out[part] : &scratch;
        if (!parse_part(&p, slot)) return false;
        part++;
        if (*p == '\0') break;
        if (*p != '.') return false;
        p++;
    }
    return part >= 2;
}

static bool newer_version(const char *remote, const char *mine) {
    int a[4], b[4];
    if (!parse_numbers(remote, a) || !parse_numbers(mine, b)) return false;
    for (int i = 0; i < 4; i++) {
        if (a[i] != b[i]) return a[i] > b[i];
    }
    return false;
}

static void feed_url(wchar_t *url, int cap) {
    const char *override = getenv("BLOODYM_UPDATE_FEED");
    if (override && override[0]) {
        MultiByteToWideChar(CP_UTF8, 0, override, -1, url, cap);
        return;
    }
    swprintf(url, (size_t)cap, L"https://%ls%ls", FEED_HOST, FEED_PATH);
}

static bool split_url(const wchar_t *url, wchar_t *host, wchar_t *path, INTERNET_PORT *port, bool *secure) {
    URL_COMPONENTS parts;
    memset(&parts, 0, sizeof(parts));
    parts.dwStructSize = sizeof(parts);
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 512;
    if (!WinHttpCrackUrl(url, 0, 0, &parts)) return false;
    *port = parts.nPort;
    *secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    return true;
}

static bool grow_body(char **body, size_t *cap, size_t need) {
    while (need > *cap) *cap *= 2;
    char *grown = (char *)realloc(*body, *cap + 1);
    if (!grown) return false;
    *body = grown;
    return true;
}

static DWORD available(HINTERNET request) {
    DWORD got = 0;
    if (!WinHttpQueryDataAvailable(request, &got)) return 0;
    return got;
}

static bool read_into(HINTERNET request, char *dst, DWORD want, size_t *len) {
    DWORD read = 0;
    if (!WinHttpReadData(request, dst, want, &read) || read == 0) return false;
    *len += read;
    return true;
}

static int take_chunk(HINTERNET request, char **body, size_t *cap, size_t *len) {
    DWORD got = available(request);
    if (got == 0) return 0;
    if (*len + got > MAX_FEED) return -1;
    if (*len + got > *cap) {
        if (!grow_body(body, cap, *len + got)) return -1;
    }
    if (!read_into(request, *body + *len, got, len)) return 0;
    return 1;
}

static char *read_body(HINTERNET request, size_t *out_len) {
    size_t cap = 65536;
    size_t len = 0;
    char *body = (char *)malloc(cap + 1);
    if (!body) return NULL;
    int step = 1;
    while (step == 1) step = take_chunk(request, &body, &cap, &len);
    if (step < 0) {
        free(body);
        return NULL;
    }
    body[len] = '\0';
    *out_len = len;
    return body;
}

static DWORD http_status(HINTERNET request) {
    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) return 0;
    return status;
}

static char *fetch_response(HINTERNET request, size_t *out_len) {
    const wchar_t *headers = L"User-Agent: Bloodym\r\nAccept: application/vnd.github+json\r\n";
    if (!WinHttpSendRequest(request, headers, (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) return NULL;
    if (!WinHttpReceiveResponse(request, NULL)) return NULL;
    if (http_status(request) != 200) return NULL;
    return read_body(request, out_len);
}

static char *fetch_over(HINTERNET session, const wchar_t *host, INTERNET_PORT port, const wchar_t *path, bool secure, size_t *out_len) {
    HINTERNET connect = WinHttpConnect(session, host, port, 0);
    if (!connect) return NULL;
    DWORD flags = secure ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = WinHttpOpenRequest(connect, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    char *body = NULL;
    if (request) body = fetch_response(request, out_len);
    if (request) WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    return body;
}

static char *fetch_feed(size_t *out_len) {
    wchar_t url[1024];
    wchar_t host[256];
    wchar_t path[512];
    INTERNET_PORT port = 0;
    bool secure = false;
    feed_url(url, 1024);
    if (!split_url(url, host, path, &port, &secure)) return NULL;
    HINTERNET session = WinHttpOpen(L"Bloodym", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return NULL;
    WinHttpSetTimeouts(session, 30000, 30000, 30000, 30000);
    char *body = fetch_over(session, host, port, path, secure, out_len);
    WinHttpCloseHandle(session);
    return body;
}

static char *json_string_after(const char *body, const char *needle, size_t *out_len) {
    const char *at = strstr(body, needle);
    if (!at) return NULL;
    at += strlen(needle);
    const char *end = strchr(at, '"');
    if (!end) return NULL;
    size_t len = (size_t)(end - at);
    char *copy = (char *)malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, at, len);
    copy[len] = '\0';
    *out_len = len;
    return copy;
}

static bool valid_tag(const char *tag, size_t tag_len, const char *mine) {
    int remote[4];
    int local[4];
    if (!tag) return false;
    if (tag_len <= 1 || tag[0] != 'v') return false;
    if (!parse_numbers(tag + 1, remote)) return false;
    return parse_numbers(mine, local);
}

static int report_release(const char *body, const char *mine) {
    size_t tag_len = 0;
    char *tag = json_string_after(body, "\"tag_name\":\"", &tag_len);
    if (!valid_tag(tag, tag_len, mine)) {
        fputs("bloodym-update: unexpected release feed\n", stderr);
        free(tag);
        return 1;
    }
    if (newer_version(tag + 1, mine) && strstr(body, ASSET_NAME) != NULL) printf("manual %s\n", tag + 1);
    else puts("none");
    free(tag);
    return 0;
}

static int check(void) {
    char mine[64];
    if (!load_version(mine, sizeof(mine))) {
        fputs("bloodym-update: cannot read version\n", stderr);
        return 1;
    }
    size_t len = 0;
    char *body = fetch_feed(&len);
    if (!body) {
        fputs("bloodym-update: cannot reach the release feed\n", stderr);
        return 1;
    }
    int rc = report_release(body, mine);
    free(body);
    return rc;
}

static int page(void) {
    HINSTANCE opened = ShellExecuteW(NULL, L"open", RELEASE_PAGE, NULL, NULL, SW_SHOWNORMAL);
    return (INT_PTR)opened > 32 ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "check") == 0) return check();
    if (argc == 2 && strcmp(argv[1], "page") == 0) return page();
    fputs("usage: bloodym-update check | page\n", stderr);
    return 2;
}
