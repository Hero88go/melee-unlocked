// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "mu_host.h"
#include <string>
#include <vector>

extern "C" {
extern uintptr_t mu_ios_memory_base;
uintptr_t mu_ios_widen(uint32_t address);
uint32_t mu_ios_narrow(uintptr_t pointer);
int32_t mu_game_entry(const MuHostApi*, MuGameApi*);
}
namespace mu_static {
bool reserve(std::string *error);
void release();
bool prepare(std::vector<MuStateRegion>& mappings, std::vector<MuStateRegion>& writable, std::string *error);
uint8_t* audio(uint32_t address, uint32_t size);
uint8_t* memory(uint32_t address, uint32_t size);
}
