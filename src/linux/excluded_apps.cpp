#include "excluded_apps.h"

#include <algorithm>
#include <sstream>

#include "linux_settings.h"

namespace
{
    bool Shares(const std::vector<std::string> &a, const std::vector<std::string> &normalized)
    {
        return std::any_of(a.begin(), a.end(), [&](const std::string &id) {
            return std::find(normalized.begin(), normalized.end(), ExcludedApps::Normalized(id)) != normalized.end();
        });
    }

    // What the file can hold: no line breaks, no field separators.
    std::string Plain(std::string text, char separator)
    {
        for (char &c : text)
            if (static_cast<unsigned char>(c) < ' ' || c == separator)
                c = ' ';
        return text;
    }
}

bool ExcludedApps::IsTerminal(const std::vector<std::string> &ids) { return Shares(ids, Terminals()); }

std::string ExcludedApps::Normalized(std::string_view id)
{
    std::string text(id);
    for (char &c : text)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    constexpr std::string_view suffix = ".desktop";
    // Some names end in it themselves ("com.bitwarden.desktop"): all of them
    // go, so a name stays the same when normalized again.
    while (text.size() > suffix.size() && text.ends_with(suffix))
        text.resize(text.size() - suffix.size());
    return text;
}

ExcludedApps ExcludedApps::Load(const std::filesystem::path &file)
{
    ExcludedApps apps;
    std::istringstream lines(ReadWholeFile(file));
    std::string line;
    while (std::getline(lines, line))
    {
        if (line.size() < 2 || (line[0] != '-' && line[0] != '+'))
            continue;
        std::istringstream fields(line.substr(1));
        std::string ids;
        std::string name;
        std::getline(fields, ids, '\t');
        std::getline(fields, name);
        ExcludedApp app;
        std::istringstream all(ids);
        for (std::string id; std::getline(all, id, ',');)
            if (!id.empty())
                app.ids.push_back(Normalized(id));
        if (app.ids.empty())
            continue;
        app.name = name.empty() ? app.ids[0] : name;
        if (line[0] == '-')
            apps._takenOut.push_back(app.ids[0]);
        else
            apps._added.push_back(std::move(app));
    }
    return apps;
}

bool ExcludedApps::Save(const std::filesystem::path &file) const
{
    std::string text;
    for (const std::string &id : _takenOut)
        text += "-" + id + "\n";
    for (const ExcludedApp &app : _added)
    {
        std::string ids;
        for (const std::string &id : app.ids)
            ids += (ids.empty() ? "" : ",") + id;
        text += "+" + ids + "\t" + Plain(app.name, '\t') + "\n";
    }
    return WriteWholeFile(file, text);
}

bool ExcludedApps::Excludes(const std::vector<std::string> &ids) const
{
    if (IsTerminal(ids))
        return true;
    for (const ExcludedApp &app : _added)
        if (Shares(ids, app.ids))
            return true;
    for (const ExcludedApp &app : Defaults())
        if (Shares(ids, app.ids) && std::find(_takenOut.begin(), _takenOut.end(), app.ids[0]) == _takenOut.end())
            return true;
    return false;
}

void ExcludedApps::Set(const ExcludedApp &app, bool excluded)
{
    ExcludedApp stored{ app.name, {} };
    for (const std::string &id : app.ids)
    {
        std::string plain = Plain(Normalized(id), ',');
        if (!plain.empty() && std::find(stored.ids.begin(), stored.ids.end(), plain) == stored.ids.end())
            stored.ids.push_back(plain);
    }
    std::erase_if(_added, [&](const ExcludedApp &one) { return Shares(stored.ids, one.ids); });
    bool known = false;
    for (const ExcludedApp &one : Defaults())
    {
        if (!Shares(stored.ids, one.ids))
            continue;
        known = true;
        std::erase(_takenOut, one.ids[0]);
        if (!excluded)
            _takenOut.push_back(one.ids[0]);
    }
    if (excluded && !known && !stored.ids.empty())
        _added.push_back(std::move(stored));
}
