// Folder picker for Windows (IFileOpenDialog) and Linux (zenity / kdialog). macOS lives in NativeDialogMac.mm.
#include "NativeDialog.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>
#include <string>

namespace Chroma {

static std::wstring Utf8ToWide(const std::string& s) {
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    std::wstring w(len > 0 ? len - 1 : 0, 0);
    if (len > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], len);
    return w;
}
static std::string WideToUtf8(const wchar_t* w) {
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    std::string s(len > 0 ? len - 1 : 0, 0);
    if (len > 0) WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], len, NULL, NULL);
    return s;
}

std::string PickFolderDialog(const std::string& initialDir, const std::string& title) {
    std::string result;
    HRESULT hrInit = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        std::wstring wtitle = Utf8ToWide(title);
        dlg->SetTitle(wtitle.c_str());
        if (!initialDir.empty()) {
            IShellItem* folder = nullptr;
            std::wstring wdir = Utf8ToWide(initialDir);
            if (SUCCEEDED(SHCreateItemFromParsingName(wdir.c_str(), NULL, IID_PPV_ARGS(&folder)))) {
                dlg->SetFolder(folder);
                folder->Release();
            }
        }
        if (SUCCEEDED(dlg->Show(GetActiveWindow()))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    result = WideToUtf8(path);
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dlg->Release();
    }
    if (SUCCEEDED(hrInit)) CoUninitialize();
    return result;
}

} // namespace Chroma

#elif !defined(__APPLE__)
#include <cstdio>
#include <cstdlib>
#include <string>

namespace Chroma {

static std::string RunCapture(const std::string& cmd) {
    std::string out;
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) return out;
    char buf[1024];
    while (fgets(buf, sizeof(buf), p)) out += buf;
    int rc = pclose(p);
    if (rc != 0) return "";
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

static std::string ShellQuote(const std::string& s) {
    std::string q = "'";
    for (char c : s) { if (c == '\'') q += "'\\''"; else q += c; }
    return q + "'";
}

std::string PickFolderDialog(const std::string& initialDir, const std::string& title) {
    std::string start = initialDir.empty() ? "" : (" --filename=" + ShellQuote(initialDir + "/"));
    std::string r = RunCapture("command -v zenity >/dev/null 2>&1 && zenity --file-selection --directory --title=" + ShellQuote(title) + start + " 2>/dev/null");
    if (!r.empty()) return r;
    r = RunCapture("command -v kdialog >/dev/null 2>&1 && kdialog --getexistingdirectory " + ShellQuote(initialDir.empty() ? "." : initialDir) + " --title " + ShellQuote(title) + " 2>/dev/null");
    return r;
}

} // namespace Chroma
#endif
