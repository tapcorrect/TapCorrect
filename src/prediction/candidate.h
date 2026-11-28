#pragma once

#include <string>

// Only `text`, `kind`, and `score` are populated by prefix completion;
// `confidence`, `replaceCharacters`, and `appendSpace` are here so
// autocorrect and next-word prediction don't need to change this struct's
// shape.
enum class CandidateKind
{
    Original,
    Completion,
    Correction,
    NextWord,
    Phrase
};

struct Candidate
{
    std::wstring text;
    CandidateKind kind = CandidateKind::Completion;
    float score = 0.0f;
    float confidence = 0.0f;
    int replaceCharacters = 0;
    bool appendSpace = true;
};
