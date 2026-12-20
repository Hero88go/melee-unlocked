// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "mu_host.h"
#include <filesystem>
namespace mu_recording {
void install(MuHostApi& api, const std::filesystem::path &directory);
void finish();
bool play(MuHostApi& api, const std::string& file);
void closeReplay();
}
