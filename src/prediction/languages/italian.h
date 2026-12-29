#pragma once

#include "language_rules.h"

std::unique_ptr<LanguageRules> MakeItalianRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts);
