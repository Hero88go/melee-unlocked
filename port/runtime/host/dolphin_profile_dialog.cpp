// The Dolphin controller-profile file picker. Kept out of dolphin_profile.cpp so the parser's
// window-free tests do not link the desktop dialog implementation.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "dolphin_profile.h"
#include <iterator>
#include <string>
#include <windows.h>
#include <commdlg.h>

namespace host {

std::string dolphin_profile_choose_file() {
  wchar_t file[32768]{};
  OPENFILENAMEW dialog{}; dialog.lStructSize = sizeof dialog;
  dialog.hwndOwner = GetActiveWindow();
  dialog.lpstrFilter = L"Dolphin controller profile (*.ini)\0*.ini\0";
#ifdef _WIN32
  dialog.lpstrTitle = L"Dolphin controller profile (User\\Config\\Profiles\\GCPad)";
#else
  dialog.lpstrTitle = L"Dolphin controller profile";
#endif
  dialog.lpstrFile = file; dialog.nMaxFile = (DWORD)std::size(file);
  dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  if (!GetOpenFileNameW(&dialog)) return {};
  char utf8[32768 * 3];
  const int n = WideCharToMultiByte(CP_UTF8, 0, file, -1, utf8, (int)sizeof utf8, nullptr, nullptr);
  return n > 0 ? std::string(utf8) : std::string();
}

}  // namespace host
