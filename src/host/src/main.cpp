#include <windows.h>
#include <shellapi.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#include "app.h"
#include "host_common.h"
#include "qpk/common/log.h"

namespace qpk::host {
namespace {

void PrintUsage() {
  std::fwprintf(stderr,
                L"QuickPeek.Host.exe --pipe <name> [--parent-pid <pid>] [--prewarm]\n"
                L"                   [--file <path>] [--probe]\n");
}

// Decoder crashes are caught per Open on the IO thread; this filter is the last
// resort so a fault never walks up into the Core process.
LONG WINAPI HostCrashFilter(EXCEPTION_POINTERS*) {
  TerminateProcess(GetCurrentProcess(), static_cast<UINT>(qpk::ErrorCode::DecoderCrash));
  return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace

int RunHostApp() {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  Log::Instance().Initialize(L"QuickPeek.Host", LogLevel::Info);
  SetUnhandledExceptionFilter(HostCrashFilter);

  HostArgs args;
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv != nullptr) {
    for (int i = 1; i < argc; ++i) {
      const std::wstring arg = argv[i];
      if (arg == L"--pipe" && i + 1 < argc) {
        args.pipe_name = NormalizePipeName(argv[++i]);
      } else if (arg == L"--parent-pid" && i + 1 < argc) {
        args.parent_pid = wcstoul(argv[++i], nullptr, 10);
      } else if (arg == L"--prewarm") {
        args.prewarm = true;
      } else if (arg == L"--file" && i + 1 < argc) {
        args.file = argv[++i];
      } else if (arg == L"--probe") {
        args.probe = true;
      } else if (arg == L"--dpi" && i + 1 < argc) {
        args.dpi_override = wcstoul(argv[++i], nullptr, 10);
      }
    }
    LocalFree(argv);
  }

  if (args.pipe_name.empty() && args.file.empty()) {
    PrintUsage();
    return 1;
  }

  App app(args);
  const int exit_code = app.Run();
  Log::Instance().Shutdown();
  return exit_code;
}

}  // namespace qpk::host

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) { return qpk::host::RunHostApp(); }
