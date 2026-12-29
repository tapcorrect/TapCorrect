#include "spanish.h"

// Spanish. What it needs most is shared with every language and lives
// there: accents left out cost little in autocorrect and an accent twin
// beats a borrowed English word (casing.h, autocorrect.cpp, the engine),
// and an opening question or exclamation mark doesn't hide a sentence
// start. Rules only Spanish has go here.
namespace
{
    class SpanishRules final : public LanguageRules
    {
    public:
        SpanishRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
            : _words(words), _counts(std::move(counts))
        {
        }

        bool MarksAreLeftOut() const override { return true; }

    private:
        const Dictionary &_words;
        std::shared_ptr<const WordCounts> _counts;
    };
}

std::unique_ptr<LanguageRules> MakeSpanishRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
{
    return std::make_unique<SpanishRules>(words, std::move(counts));
}
