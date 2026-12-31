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

static bool read_version_file(const wchar_t *path, char *out, size_t cap) {
    FILE *f = _wfopen(path, L"rb");
    if (!f) return false;
    char buf[64];
    size_t got = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    while (got > 0 && (buf[got - 1] == '\n' || buf[got - 1] == '\r' || buf[got - 1] == ' ')) got--;
    if (got == 0 || got >= cap) return false;
    memcpy(out, buf, got);
    out[got] = '\0';
    return true;
}

static bool load_version(char *out, size_t cap) {
    wchar_t exe[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        wchar_t *slash = wcsrchr(exe, L'\\');
        if (slash) {
            *slash = L'\0';
            wchar_t path[MAX_PATH * 2];
            swprintf(path, MAX_PATH * 2, L"%ls\\version", exe);
            if (read_version_file(path, out, cap)) return true;
            swprintf(path, MAX_PATH * 2, L"%ls\\..\\version", exe);
            if (read_version_file(path, out, cap)) return true;
        }
    }
    if (strlen(VERSION) == 0 || strcmp(VERSION, "0") == 0) return false;
    snprintf(out, cap, "%s", VERSION);
    return true;
}

static bool parse_numbers(const char *text, int out[4]) {
    int part = 0;
    const char *p = text;
    for (int i = 0; i < 4; i++) out[i] = 0;
    if (!*p) return false;
    while (*p) {
        if (*p < '0' || *p > '9') return false;
        int value = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            value = value * 10 + (*p - '0');
            digits++;
            if (digits > 6 || value > 999999) return false;
            p++;
        }
        out[part++] = value;
        if (*p == '.') {
            p++;
            if (!*p || part >= 4) return false;
        } else if (*p) {
            return false;
        }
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

static char *fetch_feed(size_t *out_len) {
    wchar_t url[1024];
    const char *override = getenv("BLOODYM_UPDATE_FEED");
    if (override && override[0]) {
        MultiByteToWideChar(CP_UTF8, 0, override, -1, url, 1024);
    } else {
        swprintf(url, 1024, L"https://%ls%ls", FEED_HOST, FEED_PATH);
    }
    URL_COMPONENTS parts;
    memset(&parts, 0, sizeof(parts));
    parts.dwStructSize = sizeof(parts);
    wchar_t host[256], path[512];
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 512;
    if (!WinHttpCrackUrl(url, 0, 0, &parts)) return NULL;
    bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    HINTERNET session = WinHttpOpen(L"Bloodym", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return NULL;
    WinHttpSetTimeouts(session, 30000, 30000, 30000, 30000);
    HINTERNET connect = WinHttpConnect(session, host, parts.nPort, 0);
    if (!connect) { WinHttpCloseHandle(session); return NULL; }
    HINTERNET request = WinHttpOpenRequest(connect, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
    if (!request) { WinHttpCloseHandle(connect); WinHttpCloseHandle(session); return NULL; }
    const wchar_t *headers = L"User-Agent: Bloodym\r\nAccept: application/vnd.github+json\r\n";
    char *body = NULL;
    if (WinHttpSendRequest(request, headers, (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(request, NULL)) {
        DWORD status = 0;
        DWORD status_size = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            size_t cap = 65536;
            size_t len = 0;
            body = (char *)malloc(cap + 1);
            if (body) {
                for (;;) {
                    DWORD got = 0;
                    if (!WinHttpQueryDataAvailable(request, &got) || got == 0) break;
                    if (len + got > MAX_FEED) { free(body); body = NULL; break; }
                    if (len + got > cap) {
                        while (len + got > cap) cap *= 2;
                        char *grown = (char *)realloc(body, cap + 1);
                        if (!grown) { free(body); body = NULL; break; }
                        body = grown;
                    }
                    DWORD read = 0;
                    if (!WinHttpReadData(request, body + len, got, &read) || read == 0) break;
                    len += read;
                }
                if (body) {
                    body[len] = '\0';
                    *out_len = len;
                }
            }
        }
    }
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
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
    size_t tag_len = 0;
    char *tag = json_string_after(body, "\"tag_name\":\"", &tag_len);
    bool has_asset = strstr(body, ASSET_NAME) != NULL;
    int rc = 0;
    int remote[4], local[4];
    if (tag && tag_len > 1 && tag[0] == 'v' && parse_numbers(tag + 1, remote) && parse_numbers(mine, local)) {
        if (newer_version(tag + 1, mine) && has_asset) printf("manual %s\n", tag + 1);
        else puts("none");
    } else {
        fputs("bloodym-update: unexpected release feed\n", stderr);
        rc = 1;
    }
    free(tag);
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
