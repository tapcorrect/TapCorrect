#include "star_hint_file.h"

#include <cstdlib>
#include <ctime>
#include <sstream>
#include <string>

#include <sys/stat.h>

#include "../common/star_hint.h"
#include "linux_settings.h"

namespace
{
    struct State
    {
        long long since = 0;
        bool answered = false;
    };

    std::filesystem::path File() { return LinuxPaths::DataFolder() / "star_hint.txt"; }

    State Read()
    {
        State state;
        std::istringstream lines(ReadWholeFile(File()));
        std::string line;
        while (std::getline(lines, line))
        {
            if (line.rfind("since=", 0) == 0)
                state.since = std::strtoll(line.c_str() + 6, nullptr, 10);
            else if (line == "answered=1")
                state.answered = true;
        }
        return state;
    }
}

void StarHintFile::NoteStart(long long now)
{
    if (Read().since > 0)
        return;
    // Written once, at the end of the first login's setup.
    struct stat marker {};
    bool usedBefore = ::stat((LinuxPaths::ConfigFolder() / "setup-done").c_str(), &marker) == 0;
    long long since = StarHint::Start(usedBefore, usedBefore ? static_cast<long long>(marker.st_mtime) : 0, now);
    AppendToFile(File(), "since=" + std::to_string(since) + "\n");
}

bool StarHintFile::IsWeekOver(long long now)
{
    return StarHint::IsWeekOver(Read().since, now);
}

bool StarHintFile::IsDue(long long now)
{
    State state = Read();
    return StarHint::IsDue(state.since, state.answered, now);
}

void StarHintFile::SetAnswered()
{
    if (!Read().answered)
        AppendToFile(File(), "answered=1\n");
}

long long StarHintFile::Now()
{
    return static_cast<long long>(std::time(nullptr));
}
