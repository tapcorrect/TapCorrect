#include "language_rules.h"

#include "german.h"
#include "spanish.h"

// The one place that knows which module belongs to which language.
std::unique_ptr<LanguageRules> MakeLanguageRules(Languages::Language language, const Dictionary &words,
    std::shared_ptr<const WordCounts> counts)
{
    switch (language)
    {
    case Languages::Language::German: return MakeGermanRules(words, std::move(counts));
    case Languages::Language::Spanish: return MakeSpanishRules(words, std::move(counts));
    default: return std::make_unique<LanguageRules>();
    }
}
