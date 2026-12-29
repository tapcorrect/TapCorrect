#include "language_rules.h"

#include "danish.h"
#include "dutch.h"
#include "french.h"
#include "german.h"
#include "arabic.h"
#include "greek.h"
#include "hebrew.h"
#include "indonesian.h"
#include "italian.h"
#include "polish.h"
#include "russian.h"
#include "portuguese.h"
#include "romanian.h"
#include "spanish.h"
#include "swedish.h"
#include "ukrainian.h"
#include "turkish.h"
#include "czech.h"
#include "norwegian.h"

// The one place that knows which module belongs to which language.
std::unique_ptr<LanguageRules> MakeLanguageRules(Languages::Language language, const Dictionary &words,
    std::shared_ptr<const WordCounts> counts)
{
    switch (language)
    {
    case Languages::Language::German: return MakeGermanRules(words, std::move(counts));
    case Languages::Language::Spanish: return MakeSpanishRules(words, std::move(counts));
    case Languages::Language::Italian: return MakeItalianRules(words, std::move(counts));
    case Languages::Language::Portuguese: return MakePortugueseRules(words, std::move(counts));
    case Languages::Language::Dutch: return MakeDutchRules(words, std::move(counts));
    case Languages::Language::French: return MakeFrenchRules(words, std::move(counts));
    case Languages::Language::Polish: return MakePolishRules(words, std::move(counts));
    case Languages::Language::Swedish: return MakeSwedishRules(words, std::move(counts));
    case Languages::Language::Ukrainian: return MakeUkrainianRules(words, std::move(counts));
    case Languages::Language::Russian: return MakeRussianRules(words, std::move(counts));
    case Languages::Language::Indonesian: return MakeIndonesianRules(words, std::move(counts));
    case Languages::Language::Turkish: return MakeTurkishRules(words, std::move(counts));
    case Languages::Language::Czech: return MakeCzechRules(words, std::move(counts));
    case Languages::Language::Greek: return MakeGreekRules(words, std::move(counts));
    case Languages::Language::Arabic: return MakeArabicRules(words, std::move(counts));
    case Languages::Language::Norwegian: return MakeNorwegianRules(words, std::move(counts));
    case Languages::Language::Danish: return MakeDanishRules(words, std::move(counts));
    case Languages::Language::Romanian: return MakeRomanianRules(words, std::move(counts));
    case Languages::Language::Hebrew: return MakeHebrewRules(words, std::move(counts));
    default: return std::make_unique<LanguageRules>();
    }
}
