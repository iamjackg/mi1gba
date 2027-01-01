// For testing saved games on a PC.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "save.h"

extern int flashSize;   // in bytes, up to 128 KB. Others are for trying smaller memories
extern int flashPower;  // how many bytes or erased sectors are left until the power goes out, or -1
extern long flashWrites; // bytes so far
void flashLoad(const char *file); // leaves it empty if there's no such file
bool flashStore(const char *file);
