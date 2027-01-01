// What the Italian phrases are in English, from the list that tools/phrases.py makes, because the steps of the test programs have English words in them.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <string>

static std::map<std::string, std::string> english;
static void loadPhrases(const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f) { perror(path); exit(1); }
	char buf[2048];
	while (fgets(buf, sizeof buf, f)) {
		char *tab = strchr(buf, '\t');
		if (!tab) continue;
		*tab = 0;
		tab[1 + strcspn(tab + 1, "\n")] = 0;
		english[buf] = tab + 1;
	}
	fclose(f);
}
// On one line, and without the codes that aren't letters. 15 is the trademark symbol. What isn't in the list stays as it is.
static std::string translated(const char *s) {
	std::string words;
	for (; *s; s++) if ((unsigned char)*s > ' ' || *s == 0x0F) words += *s; else if (!words.empty() && words.back() != ' ') words += ' ';
	while (!words.empty() && words.back() == ' ') words.pop_back();
	auto found = english.find(words);
	return found == english.end() ? words : found->second;
}
