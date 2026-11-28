#pragma once

#include <optional>
#include <string>
#include <unordered_map>

// Handles a specific gap Autocorrector/Dictionary can't cover: an informal,
// apostrophe-less spelling that is itself a valid dictionary word (so
// Autocorrector::Suggest's "never correct a word that's already valid"
// check refuses to touch it), but whose actual intended form has an
// apostrophe - e.g. English "im" (a real, if informal, dictionary entry) ->
// "I'm", German "gehts" -> "geht's". Casing/edit-distance-based correction
// can't produce these: they're not a casing difference (CanonicalCasingOf)
// and not really a "typo" either. A small hand-curated exact-match table is
// the same kind of deliberately-simple, hand-picked mechanism as the rest
// of autocorrect's thresholds (see autocorrect.cpp) rather than trying to
// derive contractions algorithmically.
class ContractionMap
{
public:
    // File format: "typed canonical" per line, e.g. "im I'm" / "gehts
    // geht's". typed is matched case-insensitively; canonical is used
    // verbatim (including its own apostrophe/casing). Returns false if the
    // file couldn't be opened; left empty in that case rather than
    // partially loaded.
    bool LoadFromFile(const std::wstring &path);

    // lowerWord must already be lowercased, matching every other lookup
    // surface in src/prediction (Dictionary, CanonicalCasingOf).
    std::optional<std::wstring> Lookup(const std::wstring &lowerWord) const;

private:
    std::unordered_map<std::wstring, std::wstring> _map;
};
