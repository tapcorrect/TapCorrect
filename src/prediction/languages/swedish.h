#pragma once

#include "language_rules.h"

#include <memory>

std::unique_ptr<LanguageRules> MakeSwedishRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts);
