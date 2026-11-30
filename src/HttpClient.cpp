// HTTP client for Windows (WinHTTP) and Linux (curl command line). macOS lives in HttpClientMac.mm.
#include "HttpClient.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <string>

namespace Chroma {

static std::wstring Wide(const std::string& s) {
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    std::wstring w(len > 0 ? len - 1 : 0, 0);
    if (len > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], len);
    return w;
}

HttpResponse HttpPostJson(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers,
                          const std::string& body, int timeoutSeconds) {
    HttpResponse res;
    std::wstring wurl = Wide(url);
    URL_COMPONENTS uc;
    ZeroMemory(&uc, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {0}, path[2048] = {0};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) { res.error = "invalid URL"; return res; }

    HINTERNET session = WinHttpOpen(L"ChromaPro/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { res.error = "WinHttpOpen failed"; return res; }
    int ms = timeoutSeconds * 1000;
    WinHttpSetTimeouts(session, ms, ms, ms, ms);
    HINTERNET conn = WinHttpConnect(session, host, uc.nPort, 0);
    if (!conn) { res.error = "WinHttpConnect failed"; WinHttpCloseHandle(session); return res; }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET req = WinHttpOpenRequest(conn, L"POST", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req) { res.error = "WinHttpOpenRequest failed"; WinHttpCloseHandle(conn); WinHttpCloseHandle(session); return res; }

    std::wstring hdrs = L"Content-Type: application/json\r\n";
    for (const auto& h : headers) hdrs += Wide(h.first) + L": " + Wide(h.second) + L"\r\n";
    BOOL ok = WinHttpSendRequest(req, hdrs.c_str(), (DWORD)-1, (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0);
    if (ok) ok = WinHttpReceiveResponse(req, NULL);
    if (!ok) {
        char buf[64]; snprintf(buf, sizeof(buf), "WinHTTP error %lu", (unsigned long)GetLastError());
        res.error = buf;
    } else {
        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
        res.status = (int)status;
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(req, &avail) && avail > 0) {
            std::string chunk(avail, 0);
            DWORD read = 0;
            if (!WinHttpReadData(req, &chunk[0], avail, &read)) break;
            res.body.append(chunk.data(), read);
        }
        res.ok = true;
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    return res;
}

} // namespace Chroma

#elif !defined(__APPLE__)
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

namespace Chroma {

static std::string ShellQuote(const std::string& s) {
    std::string q = "'";
    for (char c : s) { if (c == '\'') q += "'\\''"; else q += c; }
    return q + "'";
}

HttpResponse HttpPostJson(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers,
                          const std::string& body, int timeoutSeconds) {
    HttpResponse res;
    char tmpl[] = "/tmp/chromapro_req_XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) { res.error = "cannot create temp file"; return res; }
    FILE* f = fdopen(fd, "wb");
    fwrite(body.data(), 1, body.size(), f);
    fclose(f);

    std::string cmd = "curl -sS -m " + std::to_string(timeoutSeconds) + " -w '\\n%{http_code}' -X POST -H 'Content-Type: application/json'";
    for (const auto& h : headers) cmd += " -H " + ShellQuote(h.first + ": " + h.second);
    cmd += " --data-binary @" + std::string(tmpl) + " " + ShellQuote(url) + " 2>&1";
    FILE* p = popen(cmd.c_str(), "r");
    std::string out;
    if (p) {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), p)) > 0) out.append(buf, n);
        int rc = pclose(p);
        if (rc != 0) { res.error = "curl failed: " + out; unlink(tmpl); return res; }
    } else {
        res.error = "cannot run curl";
        unlink(tmpl);
        return res;
    }
    unlink(tmpl);
    size_t nl = out.find_last_of('\n');
    if (nl == std::string::npos) { res.error = "unexpected curl output"; return res; }
    res.status = std::atoi(out.c_str() + nl + 1);
    res.body = out.substr(0, nl);
    res.ok = true;
    return res;
}

} // namespace Chroma
#endif
