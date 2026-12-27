// 상명고 교사 PC 통합 설정 (SM-Teacher-Setup.exe)
// 만든이: 장인균 · 상명고등학교 자연과학부
// Windows 64-bit WebView2 단독 실행 파일 (표준 Windows DLL만 사용)
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <dwmapi.h>
#include <winhttp.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <exception>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "WebView2.h"
#include "powershell_output.h"

#define DEFINE_HANDLER(NAME, IFACE, A1, A2)                                       \
  template <typename Lambda>                                                      \
  class NAME final : public IFACE {                                                     \
    LONG ref_ = 1;                                                                \
    Lambda fn_;                                                                   \
   public:                                                                        \
    explicit NAME(Lambda fn) : fn_(std::move(fn)) {}                              \
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {  \
      if (!ppv) return E_POINTER;                                                 \
      if (riid == IID_IUnknown || riid == IID_##IFACE) {                          \
        *ppv = static_cast<IFACE*>(this);                                         \
        AddRef();                                                                 \
        return S_OK;                                                              \
      }                                                                           \
      *ppv = nullptr;                                                             \
      return E_NOINTERFACE;                                                       \
    }                                                                             \
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref_); } \
    ULONG STDMETHODCALLTYPE Release() override {                                  \
      ULONG r = InterlockedDecrement(&ref_);                                      \
      if (!r) delete static_cast<NAME<Lambda>*>(this);                            \
      return r;                                                                   \
    }                                                                             \
    HRESULT STDMETHODCALLTYPE Invoke(A1 a, A2 b) override { return fn_(a, b); }   \
  };                                                                              \
  template <typename Lambda>                                                      \
  inline Microsoft::WRL::ComPtr<IFACE> Make_##NAME(Lambda fn) {                   \
    Microsoft::WRL::ComPtr<IFACE> p;                                              \
    p.Attach(new NAME<Lambda>(std::move(fn)));                                    \
    return p;                                                                     \
  }

using Microsoft::WRL::ComPtr;

#define IDI_APPICON 1
#define IDR_LOADER 200
#define IDR_INDEX 201
#define WM_APP_BRIDGE_RESULT (WM_APP + 101)

DEFINE_HANDLER(H_EnvCompleted, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment*)
DEFINE_HANDLER(H_ControllerCompleted, ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller*)
DEFINE_HANDLER(H_WebResourceRequested, ICoreWebView2WebResourceRequestedEventHandler, ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs*)
DEFINE_HANDLER(H_WindowClose, ICoreWebView2WindowCloseRequestedEventHandler, ICoreWebView2*, IUnknown*)
DEFINE_HANDLER(H_NewWindow, ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs*)
DEFINE_HANDLER(H_NavStarting, ICoreWebView2NavigationStartingEventHandler, ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*)
DEFINE_HANDLER(H_WebMessage, ICoreWebView2WebMessageReceivedEventHandler, ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*)
DEFINE_HANDLER(H_TitleChanged, ICoreWebView2DocumentTitleChangedEventHandler, ICoreWebView2*, IUnknown*)

static const wchar_t* kAppTitle = L"상명고 교사 PC 통합 설정";
static const wchar_t* kWindowClass = L"SMTeacherSetupWindow";
static const wchar_t* kVirtualHost = L"app.sm-teacher-setup.local";
static const wchar_t* kStartUrl = L"https://app.sm-teacher-setup.local/index.html";
static const COLORREF kCanvasBg = RGB(0xF5, 0xF5, 0xF7);

static HWND g_hwnd = nullptr;
static ComPtr<ICoreWebView2Environment> g_env;
static ComPtr<ICoreWebView2Controller> g_controller;
static ComPtr<ICoreWebView2> g_webview;
static HBRUSH g_bgBrush = nullptr;
static UINT g_dpi = 96;
static std::atomic<bool> g_shuttingDown{false};

// ------------------------------------------------------------------ Encoding
static std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (n <= 0) return L"";
  std::wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
  return w;
}

static std::string WideToUtf8(const std::wstring& w) {
  if (w.empty()) return "";
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (n <= 0) return "";
  std::string s(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
  return s;
}

static std::wstring ToLowerW(std::wstring s) {
  for (wchar_t& c : s) {
    if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
  }
  return s;
}

static std::string JsonEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 16);
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  return out;
}

static std::string Base64Encode(const unsigned char* data, size_t len) {
  static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((len + 2) / 3) * 4);
  for (size_t i = 0; i < len; i += 3) {
    unsigned int b0 = data[i];
    unsigned int b1 = (i + 1 < len) ? data[i + 1] : 0;
    unsigned int b2 = (i + 2 < len) ? data[i + 2] : 0;
    unsigned int v = (b0 << 16) | (b1 << 8) | b2;
    out.push_back(tbl[(v >> 18) & 0x3F]);
    out.push_back(tbl[(v >> 12) & 0x3F]);
    out.push_back((i + 1 < len) ? tbl[(v >> 6) & 0x3F] : '=');
    out.push_back((i + 2 < len) ? tbl[v & 0x3F] : '=');
  }
  return out;
}

static bool ExtractJsonString(const std::string& json, const std::string& key, std::string& out) {
  std::string needle = "\"" + key + "\"";
  size_t pos = json.find(needle);
  while (pos != std::string::npos) {
    size_t i = pos + needle.size();
    while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) ++i;
    if (i < json.size() && json[i] == ':') {
      ++i;
      while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) ++i;
      if (i < json.size() && json[i] == '"') {
        ++i;
        std::string val;
        while (i < json.size()) {
          char c = json[i++];
          if (c == '"') {
            out = val;
            return true;
          }
          if (c == '\\' && i < json.size()) {
            char esc = json[i++];
            switch (esc) {
              case '"': val.push_back('"'); break;
              case '\\': val.push_back('\\'); break;
              case '/': val.push_back('/'); break;
              case 'b': val.push_back('\b'); break;
              case 'f': val.push_back('\f'); break;
              case 'n': val.push_back('\n'); break;
              case 'r': val.push_back('\r'); break;
              case 't': val.push_back('\t'); break;
              case 'u':
                if (i + 4 <= json.size()) {
                  unsigned int cp = 0;
                  for (int k = 0; k < 4; ++k) {
                    char h = json[i + k];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= static_cast<unsigned int>(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned int>(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned int>(h - 'A' + 10);
                  }
                  i += 4;
                  if (cp < 0x80) val.push_back(static_cast<char>(cp));
                  else if (cp < 0x800) {
                    val.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                    val.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                  } else {
                    val.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                    val.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                    val.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                  }
                }
                break;
              default: val.push_back(esc); break;
            }
          } else {
            val.push_back(c);
          }
        }
        return false;
      }
      return false;
    }
    pos = json.find(needle, pos + 1);
  }
  return false;
}

// ------------------------------------------------------------ Validation
static bool IsValidSchoolIp(const std::string& ip) {
  if (ip.rfind("10.45.9.", 0) != 0) return false;
  std::string tail = ip.substr(8);
  if (tail.empty() || tail.size() > 3) return false;
  for (char c : tail) {
    if (c < '0' || c > '9') return false;
  }
  int n = std::atoi(tail.c_str());
  return n >= 1 && n <= 254;
}

static bool IsSafeHttpUrl(const std::string& url) {
  if (url.size() < 10 || url.size() > 2048) return false;
  bool okScheme = (url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0);
  if (!okScheme) return false;
  for (unsigned char c : url) {
    if (c < 0x21 || c == '"' || c == '\'' || c == '<' || c == '>') return false;
  }
  return true;
}

static std::wstring SanitizePsSingleQuoted(const std::wstring& s) {
  std::wstring out;
  out.reserve(s.size() + 8);
  for (wchar_t c : s) {
    if (c < 0x20 || c == 0x7F) continue;
    if (c == L'\'') out += L"''";
    else out.push_back(c);
  }
  return out;
}

// -------------------------------------------------------------- Paths & RC
static bool LoadResourceBytes(int id, const BYTE** data, DWORD* size) {
  HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
  if (!res) return false;
  HGLOBAL h = LoadResource(nullptr, res);
  if (!h) return false;
  *size = SizeofResource(nullptr, res);
  *data = static_cast<const BYTE*>(LockResource(h));
  return *data != nullptr && *size > 0;
}

static std::wstring KnownDir(REFKNOWNFOLDERID fid, const wchar_t* sub) {
  PWSTR p = nullptr;
  std::wstring base;
  if (SUCCEEDED(SHGetKnownFolderPath(fid, 0, nullptr, &p)) && p) {
    base = p;
    CoTaskMemFree(p);
  } else {
    wchar_t buf[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, buf);
    base = buf;
  }
  std::wstring dir = base + L"\\" + sub;
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir;
}

static std::wstring LocalAppDataDir() { return KnownDir(FOLDERID_LocalAppData, L"SMTeacherSetup"); }
static std::wstring RoamingAppDataDir() { return KnownDir(FOLDERID_RoamingAppData, L"SMTeacherSetup"); }

// --------------------------------------------------------------- WinHTTP
static bool WinHttpGetUtf8(const std::string& urlUtf8, std::string& outBody, std::string& outErr) {
  if (!IsSafeHttpUrl(urlUtf8)) {
    outErr = "허용되지 않은 URL 형식입니다.";
    return false;
  }
  std::wstring urlW = Utf8ToWide(urlUtf8);
  URL_COMPONENTSW uc = {};
  uc.dwStructSize = sizeof(uc);
  wchar_t host[256] = {};
  wchar_t path[2048] = {};
  uc.lpszHostName = host;
  uc.dwHostNameLength = 256;
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = 2048;
  if (!WinHttpCrackUrl(urlW.c_str(), 0, 0, &uc)) {
    outErr = "URL을 분석하지 못했습니다.";
    return false;
  }

  HINTERNET hSession = WinHttpOpen(L"SMTeacherSetup/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSession) { outErr = "네트워크 세션을 열지 못했습니다."; return false; }
  WinHttpSetTimeouts(hSession, 10000, 10000, 15000, 15000);
  DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
  WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

  HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
  if (!hConnect) {
    WinHttpCloseHandle(hSession);
    outErr = "서버에 연결하지 못했습니다.";
    return false;
  }

  DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
  HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
  if (!hReq) {
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    outErr = "HTTP 요청을 생성하지 못했습니다.";
    return false;
  }

  bool ok = false;
  if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
      WinHttpReceiveResponse(hReq, nullptr)) {
    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    if (status >= 200 && status < 300) {
      outBody.clear();
      const size_t kMaxBytes = 4 * 1024 * 1024;
      DWORD avail = 0;
      while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
        if (outBody.size() + avail > kMaxBytes) break;
        std::vector<char> buf(avail);
        DWORD readBytes = 0;
        if (!WinHttpReadData(hReq, buf.data(), avail, &readBytes) || readBytes == 0) break;
        outBody.append(buf.data(), readBytes);
      }
      ok = true;
    } else {
      outErr = "서버 응답 오류 (HTTP " + std::to_string(status) + ")";
    }
  } else {
    outErr = "인터넷 연결 또는 서버 응답을 확인해 주세요.";
  }

  WinHttpCloseHandle(hReq);
  WinHttpCloseHandle(hConnect);
  WinHttpCloseHandle(hSession);
  return ok;
}

// ------------------------------------------------------------ PowerShell
struct PsResult {
  bool launched = false;
  DWORD exitCode = 1;
  std::string output;
};

static PsResult RunPowerShellEncoded(const std::wstring& script, DWORD timeoutMs = 45000) {
  PsResult res;
  std::wstring full = L"$ProgressPreference = 'SilentlyContinue'; $InformationPreference = 'SilentlyContinue'; $WarningPreference = 'SilentlyContinue'; \r\n"
                      L"[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)\r\n"
                      L"$OutputEncoding = [System.Text.UTF8Encoding]::new($false)\r\n"
                      L"$ErrorActionPreference = 'Stop'\r\n" + script;
  const unsigned char* raw = reinterpret_cast<const unsigned char*>(full.data());
  std::string b64 = Base64Encode(raw, full.size() * sizeof(wchar_t));
  std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand " + Utf8ToWide(b64);

  SECURITY_ATTRIBUTES sa = {};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;

  HANDLE hRead = nullptr, hWrite = nullptr;
  HANDLE hErrRead = nullptr, hErrWrite = nullptr;
  if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
    res.output = "PowerShell을 실행하지 못했습니다.";
    return res;
  }
  if (!CreatePipe(&hErrRead, &hErrWrite, &sa, 0)) {
    CloseHandle(hRead);
    CloseHandle(hWrite);
    res.output = "PowerShell을 실행하지 못했습니다.";
    return res;
  }
  SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(hErrRead, HANDLE_FLAG_INHERIT, 0);

  STARTUPINFOW si = {};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput = hWrite;
  si.hStdError = hErrWrite;

  PROCESS_INFORMATION pi = {};
  std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back(L'\0');

  BOOL created = CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, TRUE,
                                CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  CloseHandle(hWrite);
  CloseHandle(hErrWrite);
  if (!created) {
    CloseHandle(hRead);
    CloseHandle(hErrRead);
    res.output = "PowerShell을 실행하지 못했습니다.";
    return res;
  }

  res.launched = true;
  std::string out, err;
  auto readPipe = [](HANDLE h, std::string* dest) {
    char buf[4096];
    DWORD got = 0;
    while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0) {
      const size_t limit = 512 * 1024;
      if (dest->size() < limit) dest->append(buf, std::min(static_cast<size_t>(got), limit - dest->size()));
    }
  };
  std::thread reader(readPipe, hRead, &out);
  std::thread errReader(readPipe, hErrRead, &err);

  DWORD wait = WaitForSingleObject(pi.hProcess, timeoutMs);
  bool timedOut = wait == WAIT_TIMEOUT;
  if (timedOut) {
    TerminateProcess(pi.hProcess, 124);
    WaitForSingleObject(pi.hProcess, 2000);
    res.exitCode = 124;
  } else {
    GetExitCodeProcess(pi.hProcess, &res.exitCode);
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  if (reader.joinable()) reader.join();
  if (errReader.joinable()) errReader.join();
  CloseHandle(hRead);
  CloseHandle(hErrRead);

  res.output = selectPsOutput(timedOut, res.exitCode, out, err);
  return res;
}

// ------------------------------------------------------------ Bridge Dispatch
static std::string MakeErrJson(const std::string& id, const std::string& err) {
  return "{\"id\":\"" + JsonEscape(id) + "\",\"ok\":false,\"error\":\"" + JsonEscape(err) + "\"}";
}

static std::string MakeOkMsgJson(const std::string& id, const std::string& msg) {
  return "{\"id\":\"" + JsonEscape(id) + "\",\"ok\":true,\"message\":\"" + JsonEscape(msg) + "\"}";
}

static std::string HandleActionSync(const std::string& id, const std::string& action, const std::string& rawJson) {
  if (action == "httpGet") {
    std::string url;
    if (!ExtractJsonString(rawJson, "url", url)) return MakeErrJson(id, "URL이 비어 있습니다.");
    std::string body, err;
    if (!WinHttpGetUtf8(url, body, err)) return MakeErrJson(id, err);
    return "{\"id\":\"" + JsonEscape(id) + "\",\"ok\":true,\"body\":\"" + JsonEscape(body) + "\"}";
  }

  if (action == "loadConfig") {
    std::wstring path = RoamingAppDataDir() + L"\\config.json";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    std::string customUrl;
    if (f != INVALID_HANDLE_VALUE) {
      DWORD sz = GetFileSize(f, nullptr);
      if (sz > 0 && sz < 65536) {
        std::string content(sz, '\0');
        DWORD got = 0;
        if (ReadFile(f, &content[0], sz, &got, nullptr)) {
          ExtractJsonString(content, "customApiUrl", customUrl);
        }
      }
      CloseHandle(f);
    }
    return "{\"id\":\"" + JsonEscape(id) + "\",\"ok\":true,\"customApiUrl\":\"" + JsonEscape(customUrl) + "\"}";
  }

  if (action == "saveConfig") {
    std::string customUrl;
    ExtractJsonString(rawJson, "customApiUrl", customUrl);
    if (!customUrl.empty() && !IsSafeHttpUrl(customUrl)) {
      return MakeErrJson(id, "올바른 https:// 또는 http:// 주소를 입력해 주세요.");
    }
    std::wstring path = RoamingAppDataDir() + L"\\config.json";
    std::string content = "{\"customApiUrl\":\"" + JsonEscape(customUrl) + "\"}\n";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return MakeErrJson(id, "설정 파일을 저장하지 못했습니다.");
    DWORD written = 0;
    WriteFile(f, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
    CloseHandle(f);
    return MakeOkMsgJson(id, "설정을 저장했습니다.");
  }

  if (action == "openUrl") {
    std::string url;
    if (!ExtractJsonString(rawJson, "url", url) || !IsSafeHttpUrl(url)) {
      return MakeErrJson(id, "유효하지 않은 웹 주소입니다.");
    }
    std::wstring urlW = Utf8ToWide(url);
    ShellExecuteW(nullptr, L"open", urlW.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return MakeOkMsgJson(id, "브라우저에서 열었습니다.");
  }

  if (action == "copyText") {
    std::string text;
    ExtractJsonString(rawJson, "text", text);
    std::wstring w = Utf8ToWide(text);
    if (OpenClipboard(nullptr)) {
      EmptyClipboard();
      HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
      if (hMem) {
        void* p = GlobalLock(hMem);
        if (p) {
          std::memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
          GlobalUnlock(hMem);
          SetClipboardData(CF_UNICODETEXT, hMem);
        }
      }
      CloseClipboard();
      return MakeOkMsgJson(id, "복사 완료");
    }
    return MakeErrJson(id, "클립보드에 접근하지 못했습니다.");
  }

  if (action == "applyIp") {
    std::string ip;
    if (!ExtractJsonString(rawJson, "ip", ip) || !IsValidSchoolIp(ip)) {
      return MakeErrJson(id, "유효하지 않은 학교 IP 주소입니다.");
    }
    std::wstring ipW = Utf8ToWide(ip);
    std::wstring ps =
        L"$targetIp = '" + ipW + L"'\r\n"
        L"$gw = '10.45.9.254'\r\n"
        L"$dns = '210.220.163.82'\r\n"
        L"$wired = @(Get-NetAdapter -Physical -ErrorAction SilentlyContinue | Where-Object {\r\n"
        L"  $_.PhysicalMediaType -like '*802.3*' -or ($_.InterfaceDescription -notmatch 'Wi-Fi|Wireless|Bluetooth|Virtual|Hyper-V|VMware|Loopback|TAP|VPN' -and $_.Name -notmatch 'Wi-Fi|Bluetooth|vEthernet')\r\n"
        L"})\r\n"
        L"$active = $wired | Where-Object { $_.Status -eq 'Up' } | Select-Object -First 1\r\n"
        L"if (-not $active) { Write-Output 'ERR:유선 LAN 케이블이 연결된 네트워크 어댑터를 찾을 수 없습니다. 랜선 연결을 확인해 주세요.'; exit 1 }\r\n"
        L"$notes = @()\r\n"
        L"foreach ($nic in $wired) {\r\n"
        L"  if ($nic.ifIndex -eq $active.ifIndex) { continue }\r\n"
        L"  $otherIps = @(Get-NetIPAddress -InterfaceIndex $nic.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $_.IPAddress -eq $targetIp -or $_.IPAddress -like '10.45.9.*' })\r\n"
        L"  if ($otherIps.Count -gt 0) {\r\n"
        L"    Get-NetIPAddress -InterfaceIndex $nic.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue | Remove-NetIPAddress -Confirm:$false -ErrorAction SilentlyContinue\r\n"
        L"    Get-NetRoute -InterfaceIndex $nic.ifIndex -AddressFamily IPv4 -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue | Remove-NetRoute -Confirm:$false -ErrorAction SilentlyContinue\r\n"
        L"    Set-NetIPInterface -InterfaceIndex $nic.ifIndex -Dhcp Enabled -ErrorAction SilentlyContinue\r\n"
        L"    Set-DnsClientServerAddress -InterfaceIndex $nic.ifIndex -ResetServerAddresses -ErrorAction SilentlyContinue\r\n"
        L"    $notes += ('미연결 어댑터 [' + $nic.Name + ']의 기존 고정 IP 충돌을 DHCP로 정리했습니다.')\r\n"
        L"  }\r\n"
        L"}\r\n"
        L"Get-NetIPAddress -InterfaceIndex $active.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue | Remove-NetIPAddress -Confirm:$false -ErrorAction SilentlyContinue\r\n"
        L"Get-NetRoute -InterfaceIndex $active.ifIndex -AddressFamily IPv4 -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue | Remove-NetRoute -Confirm:$false -ErrorAction SilentlyContinue\r\n"
        L"New-NetIPAddress -InterfaceIndex $active.ifIndex -IPAddress $targetIp -PrefixLength 24 -DefaultGateway $gw | Out-Null\r\n"
        L"Set-DnsClientServerAddress -InterfaceIndex $active.ifIndex -ServerAddresses @($dns) | Out-Null\r\n"
        L"Start-Sleep -Milliseconds 600\r\n"
        L"$verify = Get-NetIPAddress -InterfaceIndex $active.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue | Select-Object -First 1\r\n"
        L"Write-Output ('어댑터: ' + $active.Name + ' (' + $active.InterfaceDescription + ')')\r\n"
        L"Write-Output ('적용 IP: ' + $verify.IPAddress + ' / 255.255.255.0')\r\n"
        L"Write-Output ('게이트웨이: ' + $gw + '  |  DNS: ' + $dns)\r\n"
        L"foreach ($n in $notes) { Write-Output ('참고: ' + $n) }\r\n";

    PsResult r = RunPowerShellEncoded(ps);
    if (r.exitCode == 0) return MakeOkMsgJson(id, r.output);
    std::string err = r.output;
    if (err.rfind("ERR:", 0) == 0) err = err.substr(4);
    if (err.empty()) err = "IP 적용 중 오류가 발생했습니다. 관리자 권한 및 LAN 연결을 확인해 주세요.";
    return MakeErrJson(id, err);
  }

  if (action == "installPrinter") {
    std::string ip, name;
    if (!ExtractJsonString(rawJson, "ip", ip) || !IsValidSchoolIp(ip)) {
      return MakeErrJson(id, "유효하지 않은 프린터 IP 주소입니다.");
    }
    ExtractJsonString(rawJson, "name", name);
    if (name.empty()) name = "상명고 프린터 " + ip;
    std::wstring ipW = Utf8ToWide(ip);
    std::wstring nameW = SanitizePsSingleQuoted(Utf8ToWide(name));
    std::wstring ps =
        L"$ip = '" + ipW + L"'\r\n"
        L"$pName = '" + nameW + L"'\r\n"
        L"$portName = 'IP_' + $ip\r\n"
        L"$existingPort = Get-PrinterPort -Name $portName -ErrorAction SilentlyContinue\r\n"
        L"if (-not $existingPort) {\r\n"
        L"  Add-PrinterPort -Name $portName -PrinterHostAddress $ip\r\n"
        L"}\r\n"
        L"$existingPrinter = Get-Printer -Name $pName -ErrorAction SilentlyContinue\r\n"
        L"if ($existingPrinter) {\r\n"
        L"  Set-Printer -Name $pName -PortName $portName\r\n"
        L"  Write-Output ('기존 프린터 [' + $pName + ']의 포트를 ' + $portName + ' (' + $ip + ')으로 갱신했습니다.')\r\n"
        L"  exit 0\r\n"
        L"}\r\n"
        L"$drivers = @(Get-PrinterDriver -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name)\r\n"
        L"$chosen = $drivers | Where-Object { $_ -match 'Samsung|Sindoh|HP|Canon|Ricoh|Fuji|Xerox|Universal.*PCL6|PCL6' -and $_ -notmatch 'Fax|XPS|PDF|OneNote' } | Select-Object -First 1\r\n"
        L"if (-not $chosen) { $chosen = $drivers | Where-Object { $_ -eq 'Microsoft PCL6 Class Driver' } | Select-Object -First 1 }\r\n"
        L"if (-not $chosen) { $chosen = $drivers | Where-Object { $_ -eq 'Microsoft IPP Class Driver' } | Select-Object -First 1 }\r\n"
        L"if (-not $chosen) {\r\n"
        L"  Add-PrinterDriver -Name 'Microsoft IPP Class Driver' -ErrorAction SilentlyContinue\r\n"
        L"  $chosen = (Get-PrinterDriver -Name 'Microsoft IPP Class Driver' -ErrorAction SilentlyContinue).Name\r\n"
        L"}\r\n"
        L"if (-not $chosen) {\r\n"
        L"  Write-Output ('ERR:TCP/IP 포트(' + $portName + ')는 생성되었으나 호환 드라이버가 없습니다. 제조사 드라이버 설치 후 다시 눌러 주세요.')\r\n"
        L"  exit 1\r\n"
        L"}\r\n"
        L"Add-Printer -Name $pName -DriverName $chosen -PortName $portName\r\n"
        L"Write-Output ('프린터 [' + $pName + '] 설치 완료')\r\n"
        L"Write-Output ('포트: ' + $portName + ' (' + $ip + ')')\r\n"
        L"Write-Output ('사용 드라이버: ' + $chosen)\r\n";

    PsResult r = RunPowerShellEncoded(ps);
    if (r.exitCode == 0) return MakeOkMsgJson(id, r.output);
    std::string err = r.output;
    if (err.rfind("ERR:", 0) == 0) err = err.substr(4);
    if (err.empty()) err = "프린터 설치 중 오류가 발생했습니다.";
    return MakeErrJson(id, err);
  }

  if (action == "testPrinter") {
    std::string name;
    ExtractJsonString(rawJson, "name", name);
    std::wstring nameW = SanitizePsSingleQuoted(Utf8ToWide(name));
    std::wstring ps =
        L"$pName = '" + nameW + L"'\r\n"
        L"$p = Get-CimInstance -ClassName Win32_Printer -ErrorAction SilentlyContinue | Where-Object { $_.Name -eq $pName } | Select-Object -First 1\r\n"
        L"if (-not $p) { Write-Output 'ERR:먼저 [설치 · 포트 갱신] 버튼을 눌러 프린터를 추가해 주세요.'; exit 1 }\r\n"
        L"Invoke-CimMethod -InputObject $p -MethodName PrintTestPage | Out-Null\r\n"
        L"Write-Output ('[' + $pName + '] 테스트 페이지를 인쇄 대기열로 전송했습니다.')\r\n";

    PsResult r = RunPowerShellEncoded(ps);
    if (r.exitCode == 0) return MakeOkMsgJson(id, r.output);
    std::string err = r.output;
    if (err.rfind("ERR:", 0) == 0) err = err.substr(4);
    return MakeErrJson(id, err.empty() ? "테스트 인쇄 전송에 실패했습니다." : err);
  }

  if (action == "createShortcuts") {
    std::wstring ps =
        L"$desk = [Environment]::GetFolderPath('Desktop')\r\n"
        L"$nl = [Environment]::NewLine\r\n"
        L"$items = @(\r\n"
        L"  @{ Name='상명고 교사 지원 센터'; Url='https://sm-teacher.vercel.app' },\r\n"
        L"  @{ Name='상명고 자산관리'; Url='https://sm-asset.vercel.app' },\r\n"
        L"  @{ Name='나이스 (NEIS)'; Url='https://neis.sen.go.kr' },\r\n"
        L"  @{ Name='K-에듀파인'; Url='https://klef.sen.go.kr' },\r\n"
        L"  @{ Name='상명고등학교 홈페이지'; Url='https://sangmyung.sen.hs.kr' }\r\n"
        L")\r\n"
        L"foreach ($it in $items) {\r\n"
        L"  $path = Join-Path $desk ($it.Name + '.url')\r\n"
        L"  $body = '[InternetShortcut]' + $nl + 'URL=' + $it.Url + $nl\r\n"
        L"  [System.IO.File]::WriteAllText($path, $body, [System.Text.Encoding]::UTF8)\r\n"
        L"}\r\n"
        L"Write-Output ('바탕화면(' + $desk + ')에 학교 필수 바로가기 5종을 생성했습니다.')\r\n";

    PsResult r = RunPowerShellEncoded(ps);
    if (r.exitCode == 0) return MakeOkMsgJson(id, r.output);
    return MakeErrJson(id, r.output.empty() ? "바로가기 생성에 실패했습니다." : r.output);
  }

  if (action == "checkReadiness") {
    // Strictly READ-ONLY security & network readiness check (NEVER modifies auto-lock or AC monitor timeout!)
    std::wstring ps =
        L"$up = @()\r\n"
        L"try { $up = @(Get-NetAdapter -ErrorAction Stop | Where-Object { $_.Status -eq 'Up' }) } catch {}\r\n"
        L"$nicText = if ($up.Count -gt 0) { ($up | ForEach-Object { $_.Name }) -join ', ' } else { '연결된 어댑터 없음' }\r\n"
        L"function ConvertTo-SecurityState($v) {\r\n"
        L"  if ($null -eq $v) { return $null }\r\n"
        L"  switch -Regex ($v.ToString().Trim()) {\r\n"
        L"    '^(True|1|ON|켜기|켜짐|사용)$' { return $true }\r\n"
        L"    '^(False|0|OFF|끄기|꺼짐|사용 안 함)$' { return $false }\r\n"
        L"  }\r\n"
        L"  return $null\r\n"
        L"}\r\n"
        L"$fwNames = @('Domain','Private','Public')\r\n"
        L"$fwState = @{ Domain=$null; Private=$null; Public=$null }\r\n"
        L"try {\r\n"
        L"  foreach ($p in @(Get-NetFirewallProfile -PolicyStore ActiveStore -ErrorAction Stop)) {\r\n"
        L"    if ($null -ne $p -and $fwNames -contains [string]$p.Name) { $fwState[[string]$p.Name] = ConvertTo-SecurityState $p.Enabled }\r\n"
        L"  }\r\n"
        L"} catch {}\r\n"
        L"if (@($fwNames | Where-Object { $null -eq $fwState[$_] }).Count -gt 0) {\r\n"
        L"  try {\r\n"
        L"    $policy = New-Object -ComObject HNetCfg.FwPolicy2\r\n"
        L"    $ids = @{ Domain=1; Private=2; Public=4 }\r\n"
        L"    foreach ($n in $fwNames) {\r\n"
        L"      if ($null -eq $fwState[$n]) { $fwState[$n] = ConvertTo-SecurityState ($policy.FirewallEnabled($ids[$n])) }\r\n"
        L"    }\r\n"
        L"  } catch {}\r\n"
        L"}\r\n"
        L"if (@($fwNames | Where-Object { $null -eq $fwState[$_] }).Count -gt 0) {\r\n"
        L"  try {\r\n"
        L"    $oldEncoding = [Console]::OutputEncoding\r\n"
        L"    try {\r\n"
        L"      [Console]::OutputEncoding = [System.Text.Encoding]::GetEncoding([System.Globalization.CultureInfo]::CurrentCulture.TextInfo.OEMCodePage)\r\n"
        L"    } catch {}\r\n"
        L"    $netshLines = @(& netsh.exe advfirewall show allprofiles state 2>$null)\r\n"
        L"    [Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)\r\n"
        L"    $current = $null\r\n"
        L"    foreach ($line in $netshLines) {\r\n"
        L"      $l = [string]$line\r\n"
        L"      if ($l -match 'Domain|도메인') { $current='Domain'; continue }\r\n"
        L"      if ($l -match 'Private|개인|프라이빗') { $current='Private'; continue }\r\n"
        L"      if ($l -match 'Public|공용|공개') { $current='Public'; continue }\r\n"
        L"      if ($null -ne $current -and $l -match '^\\s*(State|상태)\\s+(.+?)\\s*$') {\r\n"
        L"        if ($null -eq $fwState[$current]) { $fwState[$current] = ConvertTo-SecurityState $Matches[2] }\r\n"
        L"      }\r\n"
        L"    }\r\n"
        L"  } catch {}\r\n"
        L"  [Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)\r\n"
        L"}\r\n"
        L"if (@($fwNames | Where-Object { $null -eq $fwState[$_] }).Count -gt 0) {\r\n"
        L"  try {\r\n"
        L"    foreach ($p in @(Get-NetFirewallProfile -ErrorAction Stop)) {\r\n"
        L"      if ($null -ne $p -and $fwNames -contains [string]$p.Name -and $null -eq $fwState[[string]$p.Name]) {\r\n"
        L"        $fwState[[string]$p.Name] = ConvertTo-SecurityState $p.Enabled\r\n"
        L"      }\r\n"
        L"    }\r\n"
        L"  } catch {}\r\n"
        L"}\r\n"
        L"$fwOn = @($fwNames | Where-Object { $fwState[$_] -eq $true })\r\n"
        L"$fwOff = @($fwNames | Where-Object { $null -ne $fwState[$_] -and $fwState[$_] -eq $false })\r\n"
        L"$fwUnknown = @($fwNames | Where-Object { $null -eq $fwState[$_] })\r\n"
        L"$fwParts = @()\r\n"
        L"if ($fwOn.Count -gt 0) { $fwParts += '활성 (' + ($fwOn -join ', ') + ')' }\r\n"
        L"if ($fwOff.Count -gt 0) { $fwParts += '비활성 (' + ($fwOff -join ', ') + ')' }\r\n"
        L"if ($fwUnknown.Count -gt 0) {\r\n"
        L"  if ($fwParts.Count -eq 0) { $fwParts += '확인 필요' } else { $fwParts += '확인 필요 (' + ($fwUnknown -join ', ') + ')' }\r\n"
        L"}\r\n"
        L"$fwText = $fwParts -join ' / '\r\n"
        L"$def = $null\r\n"
        L"try { $def = ConvertTo-SecurityState ((Get-MpComputerStatus -ErrorAction Stop).RealTimeProtectionEnabled) } catch {}\r\n"
        L"$defText = ''\r\n"
        L"if ($def -eq $true) {\r\n"
        L"  $defText = '실시간 보호 활성'\r\n"
        L"} else {\r\n"
        L"  $avActive = @()\r\n"
        L"  $avSeen = $false\r\n"
        L"  try {\r\n"
        L"    foreach ($av in @(Get-CimInstance -Namespace 'root/SecurityCenter2' -ClassName AntiVirusProduct -ErrorAction Stop)) {\r\n"
        L"      if ($null -eq $av -or $null -eq $av.productState) { continue }\r\n"
        L"      $avSeen = $true\r\n"
        L"      if (([uint32]$av.productState -band 0xF000) -eq 0x1000) { $avActive += [string]$av.displayName }\r\n"
        L"    }\r\n"
        L"  } catch {}\r\n"
        L"  if ($avActive.Count -gt 0) { $defText = '실시간 보호 활성 (' + (($avActive | Select-Object -Unique) -join ', ') + ')' }\r\n"
        L"  elseif ($null -ne $def -or $avSeen) { $defText = '비활성 (점검 필요)' }\r\n"
        L"  else { $defText = '확인 불가 (점검 필요)' }\r\n"
        L"}\r\n"
        L"$ss = $null\r\n"
        L"try { $ss = Get-ItemProperty -Path 'HKCU:\\Control Panel\\Desktop' -ErrorAction Stop } catch {}\r\n"
        L"$lockText = if ($null -ne $ss -and $ss.ScreenSaverIsSecure -eq '1') { '화면 보호기 잠금 설정됨 (읽기 전용 확인)' } else { 'Windows 전원·잠금 정책 유지 중 (변경 안 함)' }\r\n"
        L"Write-Output ('• 네트워크 연결: ' + $nicText)\r\n"
        L"Write-Output ('• Windows 방화벽: ' + $fwText)\r\n"
        L"Write-Output ('• 백신 실시간 보호: ' + $defText)\r\n"
        L"Write-Output ('• 화면 잠금 상태: ' + $lockText)\r\n";

    PsResult r = RunPowerShellEncoded(ps);
    if (r.exitCode == 0) return MakeOkMsgJson(id, r.output);
    return MakeErrJson(id, r.output.empty() ? "준비 상태 점검에 실패했습니다." : r.output);
  }

  if (action == "runDiagnostics") {
    std::wstring ps =
        L"$ErrorActionPreference = 'SilentlyContinue'\r\n"
        L"$up = @(Get-NetAdapter -Physical | Where-Object { $_.Status -eq 'Up' })\r\n"
        L"$nicStatus = if ($up.Count -gt 0) { 'ok' } else { 'err' }\r\n"
        L"$nicVal = if ($up.Count -gt 0) { ($up | Select-Object -First 1).Name } else { '연결 없음' }\r\n"
        L"$nicSub = if ($up.Count -gt 0) { ($up | ForEach-Object { $_.Name + ' (' + $_.LinkSpeed + ')' }) -join ', ' } else { '유선 랜선 또는 Wi-Fi 연결을 확인하세요.' }\r\n"
        L"$ipObj = if ($up.Count -gt 0) { Get-NetIPConfiguration -InterfaceIndex ($up | Select-Object -First 1).ifIndex } else { $null }\r\n"
        L"$ipv4 = if ($ipObj -and $ipObj.IPv4Address) { ($ipObj.IPv4Address | Select-Object -First 1).IPAddress } else { '없음' }\r\n"
        L"$gwAddr = if ($ipObj -and $ipObj.IPv4DefaultGateway) { ($ipObj.IPv4DefaultGateway | Select-Object -First 1).NextHop } else { '없음' }\r\n"
        L"$dnsAddr = if ($ipObj -and $ipObj.DNSServer) { (($ipObj.DNSServer | Where-Object { $_.AddressFamily -eq 2 }).ServerAddresses | Select-Object -First 1) } else { '없음' }\r\n"
        L"$ipStatus = if ($ipv4 -like '10.45.9.*') { 'ok' } elseif ($ipv4 -ne '없음') { 'warn' } else { 'err' }\r\n"
        L"$ipSub = 'GW ' + $gwAddr + ' · DNS ' + $dnsAddr\r\n"
        L"$gwPing = Test-Connection -ComputerName '10.45.9.254' -Count 1 -Quiet\r\n"
        L"$gwStatus = if ($gwPing) { 'ok' } else { 'err' }\r\n"
        L"$gwVal = if ($gwPing) { '응답 정상' } else { '응답 없음' }\r\n"
        L"$gwSub = if ($gwPing) { '10.45.9.254 학교 게이트웨이 연결됨' } else { '10.45.9.254에 도달할 수 없습니다.' }\r\n"
        L"$netOk = $false\r\n"
        L"try { $r = Invoke-WebRequest -Uri 'https://sm-teacher.vercel.app' -Method Head -UseBasicParsing -TimeoutSec 5; if ($r.StatusCode -ge 200 -and $r.StatusCode -lt 400) { $netOk = $true } } catch {}\r\n"
        L"$netStatus = if ($netOk) { 'ok' } else { 'err' }\r\n"
        L"$netVal = if ($netOk) { '연결 정상' } else { '연결 불가' }\r\n"
        L"$netSub = if ($netOk) { 'sm-teacher.vercel.app HTTPS 정상 응답' } else { '외부 인터넷 또는 DNS를 확인하세요.' }\r\n"
        L"$dups = @(Get-NetIPAddress -AddressFamily IPv4 | Where-Object { $_.AddressState -eq 'Duplicate' })\r\n"
        L"$dupStatus = if ($dups.Count -eq 0) { 'ok' } else { 'err' }\r\n"
        L"$dupVal = if ($dups.Count -eq 0) { '충돌 없음' } else { 'IP 충돌 감지' }\r\n"
        L"$dupSub = if ($dups.Count -eq 0) { '중복 할당된 IPv4 주소가 없습니다.' } else { ($dups.IPAddress -join ', ') + ' 중복 감지' }\r\n"
        L"$sp = Get-Service -Name Spooler\r\n"
        L"$jobs = @(Get-Printer | ForEach-Object { Get-PrintJob -PrinterName $_.Name })\r\n"
        L"$spoolStatus = if ($sp.Status -eq 'Running' -and $jobs.Count -eq 0) { 'ok' } elseif ($sp.Status -eq 'Running') { 'warn' } else { 'err' }\r\n"
        L"$spoolVal = if ($sp.Status -eq 'Running') { '실행 중' } else { '중지됨' }\r\n"
        L"$spoolSub = '대기 중인 인쇄 작업 ' + $jobs.Count + '건'\r\n"
        L"$reportLines = @('[상명고 PC 자가진단 결과]', ('PC: ' + $env:COMPUTERNAME), ('어댑터: ' + $nicVal + ' (' + $nicSub + ')'), ('IP: ' + $ipv4 + ' (' + $ipSub + ')'), ('게이트웨이: ' + $gwVal), ('외부인터넷: ' + $netVal), ('IP충돌: ' + $dupVal), ('스풀러: ' + $spoolVal + ' (' + $spoolSub + ')'))\r\n"
        L"$report = $reportLines -join [Environment]::NewLine\r\n"
        L"$obj = [ordered]@{ ok=$true; report=$report; data=[ordered]@{ nicStatus=$nicStatus; nicVal=$nicVal; nicSub=$nicSub; ipStatus=$ipStatus; ipVal=$ipv4; ipSub=$ipSub; gwStatus=$gwStatus; gwVal=$gwVal; gwSub=$gwSub; netStatus=$netStatus; netVal=$netVal; netSub=$netSub; dupStatus=$dupStatus; dupVal=$dupVal; dupSub=$dupSub; spoolStatus=$spoolStatus; spoolVal=$spoolVal; spoolSub=$spoolSub } }\r\n"
        L"$obj | ConvertTo-Json -Depth 4 -Compress\r\n";

    PsResult r = RunPowerShellEncoded(ps, 30000);
    if (r.exitCode == 0) {
      std::string json = extractPsJson(r.output);
      if (!json.empty()) {
        return "{\"id\":\"" + JsonEscape(id) + "\"," + json.substr(1);
      }
      return MakeErrJson(id, "자가진단 결과를 읽지 못했습니다. 다시 시도해 주세요.");
    }
    return MakeErrJson(id, r.output.empty() ? "자가진단 실행에 실패했습니다." : r.output);
  }

  if (action == "flushDns") {
    std::wstring ps =
        L"ipconfig /flushdns | Out-Null\r\n"
        L"Clear-DnsClientCache -ErrorAction SilentlyContinue\r\n"
        L"Write-Output 'DNS 캐시 초기화 및 네트워크 갱신을 완료했습니다.'\r\n";
    PsResult r = RunPowerShellEncoded(ps);
    if (r.exitCode == 0) return MakeOkMsgJson(id, r.output);
    return MakeErrJson(id, r.output.empty() ? "DNS 초기화에 실패했습니다." : r.output);
  }

  if (action == "resetSpooler") {
    std::wstring ps =
        L"Stop-Service -Name Spooler -Force -ErrorAction SilentlyContinue\r\n"
        L"Start-Sleep -Milliseconds 400\r\n"
        L"Remove-Item -Path 'C:\\Windows\\System32\\spool\\PRINTERS\\*' -Force -ErrorAction SilentlyContinue\r\n"
        L"Start-Service -Name Spooler\r\n"
        L"Write-Output '프린터 스풀러를 재시작하고 막힌 인쇄 대기열을 모두 비웠습니다.'\r\n";
    PsResult r = RunPowerShellEncoded(ps);
    if (r.exitCode == 0) return MakeOkMsgJson(id, r.output);
    return MakeErrJson(id, r.output.empty() ? "프린터 스풀러 재시작에 실패했습니다." : r.output);
  }

  return MakeErrJson(id, "알 수 없는 요청입니다: " + action);
}

static void HandleWebMessage(const std::wstring& msgW) {
  std::string raw = WideToUtf8(msgW);
  std::string id, action;
  if (!ExtractJsonString(raw, "id", id) || !ExtractJsonString(raw, "action", action)) return;

  std::thread([id, action, raw]() {
    std::string response;
    try {
      response = HandleActionSync(id, action, raw);
    } catch (const std::exception& e) {
      response = MakeErrJson(id, std::string("내부 오류: ") + e.what());
    } catch (...) {
      response = MakeErrJson(id, "알 수 없는 내부 오류가 발생했습니다.");
    }
    if (!g_shuttingDown.load() && g_hwnd) {
      auto* payload = new std::wstring(Utf8ToWide(response));
      if (!PostMessageW(g_hwnd, WM_APP_BRIDGE_RESULT, 0, reinterpret_cast<LPARAM>(payload))) {
        delete payload;
      }
    }
  }).detach();
}

// ------------------------------------------------------------ WebView2 Loader
typedef HRESULT(STDAPICALLTYPE* FnCreateEnvWithOptions)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*,
                                                        ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
typedef HRESULT(STDAPICALLTYPE* FnGetVersion)(PCWSTR, LPWSTR*);
static FnCreateEnvWithOptions pCreateEnv = nullptr;
static FnGetVersion pGetVersion = nullptr;

static bool LoadWebView2Loader() {
  const BYTE* data = nullptr;
  DWORD size = 0;
  if (!LoadResourceBytes(IDR_LOADER, &data, &size)) return false;
  std::wstring dir = LocalAppDataDir() + L"\\runtime";
  CreateDirectoryW(dir.c_str(), nullptr);
  wchar_t name[64];
  swprintf(name, 64, L"\\WebView2Loader-x64-%lu.dll", static_cast<unsigned long>(size));
  std::wstring path = dir + name;

  bool needWrite = true;
  WIN32_FILE_ATTRIBUTE_DATA fad = {};
  if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
    ULONGLONG existing = (static_cast<ULONGLONG>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
    if (existing == size) needWrite = false;
  }
  if (needWrite) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
      DWORD written = 0;
      WriteFile(f, data, size, &written, nullptr);
      CloseHandle(f);
    }
  }
  HMODULE mod = LoadLibraryW(path.c_str());
  if (!mod) return false;
  pCreateEnv = reinterpret_cast<FnCreateEnvWithOptions>(reinterpret_cast<void*>(GetProcAddress(mod, "CreateCoreWebView2EnvironmentWithOptions")));
  pGetVersion = reinterpret_cast<FnGetVersion>(reinterpret_cast<void*>(GetProcAddress(mod, "GetAvailableCoreWebView2BrowserVersionString")));
  return pCreateEnv && pGetVersion;
}

static void ShowRuntimeMissing() {
  int r = MessageBoxW(
      g_hwnd,
      L"이 프로그램을 실행하려면 Microsoft Edge WebView2 런타임이 필요합니다.\n"
      L"(Windows 11 및 최신 Windows 10에는 기본 설치되어 있습니다.)\n\n"
      L"[예]를 누르면 공식 WebView2 설치 페이지를 브라우저로 엽니다.",
      kAppTitle, MB_YESNO | MB_ICONINFORMATION);
  if (r == IDYES) {
    ShellExecuteW(nullptr, L"open", L"https://go.microsoft.com/fwlink/p/?LinkId=2124703", nullptr, nullptr, SW_SHOWNORMAL);
  }
}

static void ResizeWebView() {
  if (!g_controller || !g_hwnd) return;
  RECT rc = {};
  GetClientRect(g_hwnd, &rc);
  g_controller->put_Bounds(rc);
}

static void HandleWebResourceRequested(ICoreWebView2WebResourceRequestedEventArgs* args) {
  if (!g_env || !args) return;
  const BYTE* data = nullptr;
  DWORD size = 0;
  if (!LoadResourceBytes(IDR_INDEX, &data, &size)) return;

  HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size);
  if (!mem) return;
  void* p = GlobalLock(mem);
  if (p) {
    std::memcpy(p, data, size);
    GlobalUnlock(mem);
  }
  ComPtr<IStream> stream;
  if (FAILED(CreateStreamOnHGlobal(mem, TRUE, &stream))) {
    GlobalFree(mem);
    return;
  }
  ComPtr<ICoreWebView2WebResourceResponse> resp;
  if (SUCCEEDED(g_env->CreateWebResourceResponse(
          stream.Get(), 200, L"OK",
          L"Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store", &resp)) && resp) {
    args->put_Response(resp.Get());
  }
}

static void ConfigureWebView() {
  if (!g_webview) return;
  ComPtr<ICoreWebView2Settings> settings;
  if (SUCCEEDED(g_webview->get_Settings(&settings)) && settings) {
    settings->put_AreDefaultContextMenusEnabled(FALSE);
    settings->put_AreDevToolsEnabled(FALSE);
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_IsZoomControlEnabled(FALSE);
    settings->put_IsBuiltInErrorPageEnabled(TRUE);
  }

  g_webview->AddWebResourceRequestedFilter((std::wstring(L"https://") + kVirtualHost + L"/*").c_str(),
                                           COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
  EventRegistrationToken token = {};
  g_webview->add_WebResourceRequested(
      Make_H_WebResourceRequested([](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
        HandleWebResourceRequested(args);
        return S_OK;
      }).Get(),
      &token);

  g_webview->add_WindowCloseRequested(
      Make_H_WindowClose([](ICoreWebView2*, IUnknown*) -> HRESULT {
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
        return S_OK;
      }).Get(),
      &token);

  g_webview->add_NewWindowRequested(
      Make_H_NewWindow([](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
        LPWSTR uri = nullptr;
        if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
          if (_wcsnicmp(uri, L"https://", 8) == 0 || _wcsnicmp(uri, L"http://", 7) == 0) {
            ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
          }
          CoTaskMemFree(uri);
        }
        args->put_Handled(TRUE);
        return S_OK;
      }).Get(),
      &token);

  g_webview->add_NavigationStarting(
      Make_H_NavStarting([](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
        LPWSTR uri = nullptr;
        if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
          std::wstring u = ToLowerW(uri);
          std::wstring prefix = ToLowerW(std::wstring(L"https://") + kVirtualHost + L"/");
          if (u.rfind(prefix, 0) != 0 && u.rfind(L"about:", 0) != 0) {
            args->put_Cancel(TRUE);
            if (u.rfind(L"https://", 0) == 0 || u.rfind(L"http://", 0) == 0) {
              ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
            }
          }
          CoTaskMemFree(uri);
        }
        return S_OK;
      }).Get(),
      &token);

  g_webview->add_WebMessageReceived(
      Make_H_WebMessage([](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
        LPWSTR s = nullptr;
        if (SUCCEEDED(args->TryGetWebMessageAsString(&s)) && s) {
          HandleWebMessage(s);
          CoTaskMemFree(s);
        }
        return S_OK;
      }).Get(),
      &token);

  g_webview->add_DocumentTitleChanged(
      Make_H_TitleChanged([](ICoreWebView2*, IUnknown*) -> HRESULT {
        SetWindowTextW(g_hwnd, kAppTitle);
        return S_OK;
      }).Get(),
      &token);

  g_webview->Navigate(kStartUrl);
}

static void CreateWebView() {
  std::wstring userData = LocalAppDataDir() + L"\\WebView2";
  HRESULT hr = pCreateEnv(
      nullptr, userData.c_str(), nullptr,
      Make_H_EnvCompleted([](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
        if (FAILED(result) || !env || g_shuttingDown.load()) {
          if (!g_shuttingDown.load()) {
            ShowRuntimeMissing();
            DestroyWindow(g_hwnd);
          }
          return S_OK;
        }
        g_env = env;
        env->CreateCoreWebView2Controller(
            g_hwnd,
            Make_H_ControllerCompleted([](HRESULT r2, ICoreWebView2Controller* controller) -> HRESULT {
              if (FAILED(r2) || !controller || g_shuttingDown.load()) {
                if (!g_shuttingDown.load()) {
                  MessageBoxW(g_hwnd, L"WebView2 창을 초기화하지 못했습니다. 프로그램을 다시 실행해 주세요.",
                              kAppTitle, MB_OK | MB_ICONERROR);
                  DestroyWindow(g_hwnd);
                }
                return S_OK;
              }
              g_controller = controller;
              controller->get_CoreWebView2(&g_webview);
              ComPtr<ICoreWebView2Controller2> c2;
              if (SUCCEEDED(controller->QueryInterface(IID_ICoreWebView2Controller2,
                                                       reinterpret_cast<void**>(c2.GetAddressOf()))) && c2) {
                COREWEBVIEW2_COLOR bg = {255, 0xF5, 0xF5, 0xF7};
                c2->put_DefaultBackgroundColor(bg);
              }
              ResizeWebView();
              ConfigureWebView();
              controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
              return S_OK;
            }).Get());
        return S_OK;
      }).Get());
  if (FAILED(hr)) {
    ShowRuntimeMissing();
    DestroyWindow(g_hwnd);
  }
}

// ------------------------------------------------------------------ WndProc
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_CREATE: {
      BOOL dark = FALSE;
      DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
      return 0;
    }
    case WM_ERASEBKGND: {
      RECT rc = {};
      GetClientRect(hwnd, &rc);
      FillRect(reinterpret_cast<HDC>(wp), &rc, g_bgBrush);
      return 1;
    }
    case WM_SIZE:
      if (g_controller) {
        if (wp == SIZE_MINIMIZED) g_controller->put_IsVisible(FALSE);
        else {
          g_controller->put_IsVisible(TRUE);
          ResizeWebView();
        }
      }
      return 0;
    case WM_MOVE:
    case WM_MOVING:
      if (g_controller) g_controller->NotifyParentWindowPositionChanged();
      return 0;
    case WM_DPICHANGED: {
      g_dpi = HIWORD(wp);
      const RECT* r = reinterpret_cast<const RECT*>(lp);
      if (r) {
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
      }
      ResizeWebView();
      return 0;
    }
    case WM_GETMINMAXINFO: {
      auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
      UINT dpi = GetDpiForWindow(hwnd);
      if (!dpi) dpi = 96;
      mmi->ptMinTrackSize.x = MulDiv(860, static_cast<int>(dpi), 96);
      mmi->ptMinTrackSize.y = MulDiv(600, static_cast<int>(dpi), 96);
      return 0;
    }
    case WM_SETFOCUS:
      if (g_controller) g_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
      return 0;
    case WM_APP_BRIDGE_RESULT: {
      auto* payload = reinterpret_cast<std::wstring*>(lp);
      if (payload) {
        if (!g_shuttingDown.load() && g_webview) {
          g_webview->PostWebMessageAsJson(payload->c_str());
        }
        delete payload;
      }
      return 0;
    }
    case WM_CLOSE:
      g_shuttingDown.store(true);
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      g_shuttingDown.store(true);
      if (g_controller) g_controller->Close();
      g_webview.Reset();
      g_controller.Reset();
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\SMTeacherSetupSingleInstance");
  if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    HWND existing = FindWindowW(kWindowClass, nullptr);
    if (existing) {
      if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
      SetForegroundWindow(existing);
    }
    CloseHandle(mutex);
    CoUninitialize();
    return 0;
  }

  g_bgBrush = CreateSolidBrush(kCanvasBg);
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = WndProc;
  wc.hInstance = hInst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = g_bgBrush;
  wc.lpszClassName = kWindowClass;
  wc.hIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                           GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
  wc.hIconSm = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                             GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
  RegisterClassExW(&wc);

  g_dpi = GetDpiForSystem();
  if (!g_dpi) g_dpi = 96;
  int w = MulDiv(1060, static_cast<int>(g_dpi), 96);
  int h = MulDiv(720, static_cast<int>(g_dpi), 96);
  RECT work = {};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  w = std::min(w, static_cast<int>(work.right - work.left));
  h = std::min(h, static_cast<int>(work.bottom - work.top));
  int x = work.left + (static_cast<int>(work.right - work.left) - w) / 2;
  int y = work.top + (static_cast<int>(work.bottom - work.top) - h) / 2;

  g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, kWindowClass, kAppTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                           x, y, w, h, nullptr, nullptr, hInst, nullptr);
  if (!g_hwnd) {
    if (mutex) CloseHandle(mutex);
    CoUninitialize();
    return 1;
  }

  ShowWindow(g_hwnd, nCmdShow == SW_SHOWMINNOACTIVE ? SW_SHOWNORMAL : nCmdShow);
  UpdateWindow(g_hwnd);

  if (!LoadWebView2Loader()) {
    ShowRuntimeMissing();
    DestroyWindow(g_hwnd);
  } else {
    LPWSTR version = nullptr;
    HRESULT hr = pGetVersion(nullptr, &version);
    bool available = SUCCEEDED(hr) && version && version[0];
    if (version) CoTaskMemFree(version);
    if (!available) {
      ShowRuntimeMissing();
      DestroyWindow(g_hwnd);
    } else {
      CreateWebView();
    }
  }

  MSG msg = {};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  g_env.Reset();
  if (g_bgBrush) DeleteObject(g_bgBrush);
  if (mutex) CloseHandle(mutex);
  CoUninitialize();
  return static_cast<int>(msg.wParam);
}
