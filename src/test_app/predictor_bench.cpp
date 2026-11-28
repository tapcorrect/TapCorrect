// Near-instant completion and cheap, confidence-thresholded autocorrection
// are design goals; this measures them directly (no TSF/COM overhead in the
// mix) rather than assuming, and sanity-checks correctness against a few
// known examples so a regression shows up as a number.
#include "../prediction/predictor.h"
#include "../prediction/autocorrect.h"

#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <vector>

namespace
{
    void BenchmarkAndReport(const wchar_t *label, int iterations, const std::function<void()> &fn)
    {
        std::vector<double> samplesUs;
        samplesUs.reserve(iterations);

        for (int i = 0; i < iterations; ++i)
        {
            auto start = std::chrono::high_resolution_clock::now();
            fn();
            auto end = std::chrono::high_resolution_clock::now();
            samplesUs.push_back(std::chrono::duration<double, std::micro>(end - start).count());
        }

        std::sort(samplesUs.begin(), samplesUs.end());
        double sum = 0;
        for (double v : samplesUs) sum += v;
        auto percentile = [&](double p) { return samplesUs[static_cast<size_t>(samplesUs.size() * p)]; };

        wprintf(L"%s over %d calls:\n", label, iterations);
        wprintf(L"  min: %.2f us\n", samplesUs.front());
        wprintf(L"  avg: %.2f us\n", sum / samplesUs.size());
        wprintf(L"  p50: %.2f us\n", percentile(0.50));
        wprintf(L"  p95: %.2f us\n", percentile(0.95));
        wprintf(L"  p99: %.2f us\n", percentile(0.99));
        wprintf(L"  max: %.2f us\n\n", samplesUs.back());
    }
}

int wmain()
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring dir(exePath);
    dir.resize(dir.find_last_of(L"\\/") + 1);
    std::wstring dictPath = dir + L"dictionaries\\en_US.txt";

    Predictor predictor;
    if (!predictor.LoadDictionary(dictPath))
    {
        wprintf(L"Failed to load dictionary: %s\n", dictPath.c_str());
        return 1;
    }
    wprintf(L"Loaded %zu words from %s\n\n", predictor.DictionaryWordCount(), dictPath.c_str());

    // --- Prefix completion ---
    const wchar_t *prefixes[] = { L"h", L"he", L"hel", L"t", L"th", L"the", L"a", L"w", L"z", L"qx" };
    size_t prefixIndex = 0;
    BenchmarkAndReport(L"Complete() [h/he/hel/t/th/the/a/w/z/qx, 3 candidates]", 100000, [&]()
    {
        volatile size_t sink = predictor.Complete(prefixes[prefixIndex % 10], 3).size();
        (void)sink;
        ++prefixIndex;
    });

    auto helResults = predictor.Complete(L"hel", 3);
    wprintf(L"\"hel\" -> ");
    for (auto &c : helResults)
        wprintf(L"%s (%.0f)  ", c.text.c_str(), c.score);
    wprintf(L"\n\n");

    // --- Autocorrect ---
    Autocorrector autocorrect(predictor.GetDictionary());
    const wchar_t *typos[] = { L"teh", L"becuase", L"wnat", L"helpp", L"xyzzy" };
    size_t typoIndex = 0;
    BenchmarkAndReport(L"Autocorrector::Suggest() [teh/becuase/wnat/helpp/xyzzy]", 20000, [&]()
    {
        auto result = autocorrect.Suggest(typos[typoIndex % 5]);
        (void)result;
        ++typoIndex;
    });

    wprintf(L"Corrections:\n");
    for (const wchar_t *typo : typos)
    {
        auto result = autocorrect.Suggest(typo);
        if (result)
            wprintf(L"  %s -> %s (confidence %.2f)\n", typo, result->text.c_str(), result->confidence);
        else
            wprintf(L"  %s -> (no correction)\n", typo);
    }

    return 0;
}
