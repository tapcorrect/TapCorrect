#include "predictor.h"

bool Predictor::LoadDictionary(const std::wstring &dictionaryPath)
{
    return _dictionary.LoadFromFile(dictionaryPath);
}

std::vector<Candidate> Predictor::Complete(std::wstring_view prefix, size_t maxResults) const
{
    std::vector<Candidate> results;
    if (prefix.empty())
        return results;

    // Completions come back lowercase (the index is lowercase); restore
    // each one's real stored casing (e.g. German nouns like "Haus").
    auto matches = _dictionary.FindCompletions(prefix, maxResults);
    results.reserve(matches.size());
    for (auto &[word, frequency] : matches)
    {
        Candidate candidate;
        candidate.text = _dictionary.CanonicalCasingOf(word);
        candidate.kind = CandidateKind::Completion;
        candidate.score = static_cast<float>(frequency);
        candidate.replaceCharacters = static_cast<int>(prefix.size());
        candidate.appendSpace = true;
        results.push_back(std::move(candidate));
    }
    return results;
}
