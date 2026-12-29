#pragma once

#include "language_rules.h"

#include <memory>

std::unique_ptr<LanguageRules> MakeNorwegianRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts);
