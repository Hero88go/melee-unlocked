// Services the windowed builds answer in settings_window_linux.cpp, for console test binaries
// that link full_runtime but no window: the SHFFL media plugin is Windows-only, so there are no
// controller media keys to hand it on Linux — the same 0 the windowed stub returns.
// SPDX-License-Identifier: GPL-2.0-or-later
namespace host { unsigned window_take_media_key() { return 0; } }
