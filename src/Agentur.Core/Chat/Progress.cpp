#include "pch.h"
#include "Chat/Progress.h"

namespace Agentur::Core::Chat
{
    Progress ProgressOf(std::vector<Item const*> const& items, double since, Setting const& setting)
    {
        auto const& say = setting.Say;
        Progress progress;
        Item const* now = nullptr;
        int steps = 0;
        for (auto item : items)
        {
            if (item->Removed || !item->Parent.empty()) continue;
            if (item->State == State::Running && (item->Kind == Kind::Activity || item->Kind == Kind::Answer)) now = item;
            steps += item->Kind == Kind::Activity && item->Started >= since;
        }
        // Nothing under way is the agent thinking of what to do next.
        if (!now) progress.Line = say(L"Thinking", {});
        else if (now->Kind == Kind::Answer) progress.Line = say(L"WorkWriting", {});
        else if (IsCommand(now->Name)) progress.Line = say(L"ToolRunsCommand", {});
        else if (!ChangedFile(*now).empty()) progress.Line = say(L"ToolChanging", {});
        else progress.Line = Json::TextOf(Describe(*now, setting), L"line");
        if (!progress.Line.empty() && progress.Line.back() != L'\x2026') progress.Line += L"\x2026";

        bool whole = since > 0 && !items.empty() && items.front()->Started <= since + 1000;
        if (whole && steps) progress.Steps = say(steps == 1 ? L"WorkStepsOne" : L"WorkStepsMany", { std::to_wstring(steps) });
        return progress;
    }
}
