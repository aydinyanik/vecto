#include "launch_files.hpp"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtWidgets/QWidget>

#ifdef _WIN32
#include <windows.h>

#include <string>
#endif

namespace vecto_desktop {

QString launch_document(const QString& path) {
  const QFileInfo info(path);
  if (info.isDir()) {
    if (info.suffix().compare(QStringLiteral("vectoproject"), Qt::CaseInsensitive) != 0) return {};
    const QFileInfo manifest(QDir(info.absoluteFilePath()).filePath(QStringLiteral("Project.vecto")));
    return manifest.isFile() ? manifest.absoluteFilePath() : QString{};
  }
  if (!info.isFile()) return {};
  const auto suffix = info.suffix().toLower();
  if (suffix == QStringLiteral("vecto") || suffix == QStringLiteral("svg") || suffix == QStringLiteral("svgz"))
    return info.absoluteFilePath();
  return {};
}

QStringList launch_documents(const QStringList& arguments) {
  QStringList documents;
  for (qsizetype index = 1; index < arguments.size(); ++index) {
    if (arguments[index].startsWith(QLatin1Char('-'))) continue;
    if (const auto document = launch_document(arguments[index]); !document.isEmpty()) documents.push_back(document);
  }
  return documents;
}

#ifdef _WIN32
namespace {

// Window property naming Vecto's main window, and the WM_COPYDATA tag ('VCTO').
constexpr wchar_t kWindowProperty[] = L"VectoDocumentWindow";
constexpr ULONG_PTR kCopyDataTag = 0x5643544F;

std::wstring process_image(DWORD process) {
  std::wstring path(32768, L'\0');
  HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
  if (!handle) return {};
  DWORD size = static_cast<DWORD>(path.size());
  const bool found = QueryFullProcessImageNameW(handle, 0, path.data(), &size) != 0;
  CloseHandle(handle);
  path.resize(found ? size : 0);
  return path;
}

struct Search final {
  std::wstring executable;
  HWND window{};
};

// Only a Vecto started from the same executable takes the files, so a release
// copy and a development build never open each other's documents.
BOOL CALLBACK find_vecto_window(HWND window, LPARAM data) {
  auto& search = *reinterpret_cast<Search*>(data);
  if (!GetPropW(window, kWindowProperty)) return TRUE;
  DWORD process{};
  GetWindowThreadProcessId(window, &process);
  if (process == GetCurrentProcessId()) return TRUE;
  const auto image = process_image(process);
  if (image.empty() ||
      CompareStringOrdinal(image.c_str(), -1, search.executable.c_str(), -1, TRUE) != CSTR_EQUAL)
    return TRUE;
  search.window = window;
  return FALSE;
}

}  // namespace

bool forward_to_running_instance(const QStringList& files) {
  if (files.isEmpty()) return false;
  Search search{process_image(GetCurrentProcessId()), nullptr};
  if (search.executable.empty()) return false;
  EnumWindows(find_vecto_window, reinterpret_cast<LPARAM>(&search));
  if (!search.window) return false;
  DWORD process{};
  GetWindowThreadProcessId(search.window, &process);
  // Explorer gave this process the foreground; pass it on to the running window.
  AllowSetForegroundWindow(process);
  const auto text = files.join(QLatin1Char('\n')).toStdWString();
  COPYDATASTRUCT data{};
  data.dwData = kCopyDataTag;
  data.cbData = static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t));
  data.lpData = const_cast<wchar_t*>(text.c_str());
  DWORD_PTR accepted{};
  // A hung window does not hold up the launch: this process then opens the files itself.
  if (!SendMessageTimeoutW(search.window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data),
                           SMTO_ABORTIFHUNG, 10000, &accepted))
    return false;
  return accepted == 1;
}

void accept_forwarded_documents(QWidget& window) {
  SetPropW(reinterpret_cast<HWND>(window.winId()), kWindowProperty, reinterpret_cast<HANDLE>(1));
}

bool forwarded_documents(void* message, QStringList& files) {
  const auto* msg = static_cast<const MSG*>(message);
  if (msg->message != WM_COPYDATA) return false;
  const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(msg->lParam);
  if (!data || data->dwData != kCopyDataTag || !data->lpData || data->cbData < sizeof(wchar_t) ||
      data->cbData % sizeof(wchar_t) != 0)
    return false;
  const auto* text = static_cast<const wchar_t*>(data->lpData);
  auto length = static_cast<qsizetype>(data->cbData / sizeof(wchar_t));
  if (text[length - 1] == L'\0') --length;
  files.clear();
  for (const auto& path : QString::fromWCharArray(text, length).split(QLatin1Char('\n'), Qt::SkipEmptyParts))
    if (const auto document = launch_document(path); !document.isEmpty()) files.push_back(document);
  return true;
}
#endif

}  // namespace vecto_desktop
