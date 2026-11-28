#pragma once

#include <string>
#include <string_view>

// Minimal UTF-8 -> UTF-16 decoder, shared by Dictionary and ContractionMap
// (both load plain-text resource files that can contain non-ASCII content -
// German umlauts/eszett, apostrophes are plain ASCII but the words around
// them aren't guaranteed to be). Written by hand rather than calling
// MultiByteToWideChar so src/prediction stays free of any Windows API
// dependency, matching its "independent of TSF/COM/Windows-UI" design -
// predictor_bench.exe can still exercise it standalone.
// Malformed sequences are skipped rather than erroring; dictionary files
// are a trusted local resource, not untrusted input.
std::wstring Utf8ToWide(const std::string &utf8);

// The other way, for the learned-words file (learned_words.h).
std::string WideToUtf8(std::wstring_view wide);
