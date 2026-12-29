#include "pch.h"
#include "MainWindow.xaml.h"
#include "Link.h"
#include "Strings.h"
#include "Native/Credentials.h"

#include <commdlg.h>
#pragma comment(lib, "comdlg32.lib")

// The agents in Settings (DESIGN.md section 12): what each has, and the one
// thing that is missing, if any. And deleting what Agentur keeps.

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using ::Agentur::Core::Json::IsSet;
using ::Agentur::Core::Json::TextOf;
using ::Agentur::Core::Json::Value;
namespace Agents = ::Agentur::Core::Agents;
namespace Credentials = ::Agentur::Native::Credentials;
namespace Link = ::Agentur::Link;
namespace Strings = ::Agentur::Strings;

namespace winrt::Agentur::implementation
{
    namespace
    {
        Microsoft::UI::Xaml::Style Look(wchar_t const* name) { return Application::Current().Resources().Lookup(box_value(name)).as<Microsoft::UI::Xaml::Style>(); }

        std::wstring StateOf(Value const& agent)
        {
            auto state = TextOf(agent, L"state");
            if (state == L"looking") return Strings::Get(L"AgentLooking");
            if (state == L"missing") return Strings::Get(L"AgentMissing");
            auto text = Strings::Format(L"AgentVersion", { TextOf(agent, L"version") });
            auto add = [&](wchar_t const* key) { text += L" \x00B7 " + Strings::Get(key); };
            if (auto key = TextOf(agent, L"key"); key == L"own") add(L"AgentOwnKey");
            else if (key == L"windows") add(L"AgentWindowsKey");
            else if (agent.Find(L"signedIn")) add(IsSet(agent, L"signedIn") ? L"AgentSignedIn" : L"AgentSignedOut");
            return text;
        }
    }

    void MainWindow::FillAgents()
    {
        // Only when it differs: a button would lose the focus. The plan is not shown here.
        auto all = Value::MakeArray();
        for (auto each : m_services->Agents)
        {
            each.Set(L"plan", Value{});
            if (auto chosen = m_services->Settings.Models.find(TextOf(each, L"id")); chosen != m_services->Settings.Models.end()) each.Set(L"chosen", chosen->second.Model + L"|" + chosen->second.Effort);
            if (auto chosen = m_services->Settings.Modes.find(TextOf(each, L"id")); chosen != m_services->Settings.Modes.end()) each.Set(L"chosenModes", chosen->second.New + L"|" + chosen->second.Continued);
            if (auto chore = m_services->Settings.ChoreModel; !chore.Model.empty()) each.Set(L"chosenChore", chore.Model + L"|" + chore.Effort);
            all.Append(each);
        }
        if (auto now = ::Agentur::Core::Json::WriteCompact(all); std::exchange(m_agentsDrawn, now) == now) return;
        AgentList().Children().Clear();
        for (auto const& each : m_services->Agents)
        {
            auto const& agent = Agents::Of(TextOf(each, L"id"));
            auto state = TextOf(each, L"state"), key = TextOf(each, L"key");
            bool there = state == L"there", missing = state == L"missing";

            Grid row;
            row.ColumnSpacing(16);
            ColumnDefinition wide, narrow;
            narrow.Width(GridLengthHelper::Auto());
            row.ColumnDefinitions().Append(wide);
            row.ColumnDefinitions().Append(narrow);
            StackPanel words;
            TextBlock name;
            name.Text(agent.Names.Agent);
            TextBlock about;
            about.Text(StateOf(each));
            about.TextWrapping(TextWrapping::Wrap);
            about.Style(Look(L"SecondaryCaption"));
            words.Children().Append(name);
            words.Children().Append(about);
            row.Children().Append(words);

            auto button = [&](wchar_t const* text, std::function<void()> work)
            {
                Button made;
                made.Content(box_value(Strings::Get(text)));
                // All of them look alike to who cannot see the row.
                Automation::AutomationProperties::SetName(made, Strings::Get(text) + L", " + agent.Names.Agent);
                made.VerticalAlignment(VerticalAlignment::Center);
                made.Click([work = std::move(work)](auto&&, auto&&) { work(); });
                Grid::SetColumn(made, 1);
                row.Children().Append(made);
            };
            auto link = [&](wchar_t const* text, std::function<void()> work)
            {
                HyperlinkButton made;
                made.Content(box_value(Strings::Get(text)));
                Automation::AutomationProperties::SetName(made, Strings::Get(text) + L", " + agent.Names.Agent);
                made.Margin(Thickness{ -11, 2, 0, 0 });
                made.Click([work = std::move(work)](auto&&, auto&&) { work(); });
                words.Children().Append(made);
            };
            auto ask = [this, id = agent.Id](wchar_t const* what) { return [this, id, what] { Ask(Link::Type::SetUpAgent, { { L"agent", id }, { L"what", what } }); }; };
            if (missing)
            {
                button(L"AgentInstall", ask(L"install"));
                link(L"AgentChoose", [this, id = agent.Id] { ChooseProgram(id); });
            }
            // One that cannot say whether it is signed in can always be asked to.
            else if (there && key.empty() && !IsSet(each, L"signedIn")) button(L"AgentSignIn", ask(L"signIn"));
            if (there && !agent.KeyVariable.empty())
            {
                if (key == L"own") link(L"KeyRemove", [this, id = agent.Id, ask]
                {
                    Credentials::Remove(id);
                    ask(L"key")();
                });
                else link(L"KeyUse", [this, id = agent.Id] { KeyAsync(id); });
            }
            if (there)
            {
                AddModels(words, each);
                // Commit and Sync are always Claude Code's.
                if (agent.Id == L"claude") AddChoreModel(words, each);
                AddModes(words, each);
            }
            AgentList().Children().Append(row);
        }
    }

    void MainWindow::AddModels(StackPanel const& where, Value const& agent)
    {
        auto id = TextOf(agent, L"id");
        auto chosen = m_services->Settings.Models.find(id);
        bool any = chosen != m_services->Settings.Models.end();
        // Known once it has been started; what is chosen can be taken away before that.
        auto models = agent.Find(L"models");
        if (!any && (!models || models->Items().empty())) return;

        StackPanel both;
        both.Orientation(Orientation::Horizontal);
        both.Spacing(12);
        both.Margin(Thickness{ 0, 8, 0, 0 });
        std::vector<std::pair<std::wstring, std::wstring>> names{ { L"", Strings::Get(L"ModelAsLast") } }, levels{ { L"", Strings::Get(L"EffortOwn") } };
        if (models)
            for (auto const& each : models->Items())
            {
                names.push_back({ TextOf(each, L"value"), TextOf(each, L"name") });
                if (!any || TextOf(each, L"value") != chosen->second.Model) continue;
                if (auto efforts = each.Find(L"efforts"))
                    for (auto const& level : efforts->Items()) levels.push_back({ level.AsString().value_or(L""), Strings::Effort(level.AsString().value_or(L"")) });
            }
        // Another model may not have the same levels.
        both.Children().Append(ChoiceBox(id, L"ModelsForNew", names, any ? chosen->second.Model : L"", [this, id](std::wstring const& model)
        {
            if (model.empty()) m_services->Settings.Models.erase(id);
            else m_services->Settings.Models[id] = { model, L"" };
        }));
        if (levels.size() > 1) both.Children().Append(ChoiceBox(id, L"EffortTitle", levels, chosen->second.Effort, [this, id](std::wstring const& level)
        {
            if (auto its = m_services->Settings.Models.find(id); its != m_services->Settings.Models.end()) its->second.Effort = level;
        }));
        where.Children().Append(both);
    }

    void MainWindow::AddChoreModel(StackPanel const& where, Value const& agent)
    {
        auto id = TextOf(agent, L"id");
        auto models = agent.Find(L"models");
        if (!models || models->Items().empty()) return;
        // Nothing chosen is Sonnet at low effort, and shown as that.
        auto now = m_services->Settings.Chore();
        // Claude Code does not list Sonnet, though it takes it: it has the
        // levels of the first one that has any.
        auto levelsOf = [models](std::wstring const& model)
        {
            std::vector<std::wstring> levels;
            for (auto const& each : models->Items())
                if (TextOf(each, L"value") == model || (model == L"sonnet" && levels.empty()))
                    if (auto efforts = each.Find(L"efforts"))
                    {
                        levels.clear();
                        for (auto const& level : efforts->Items()) levels.push_back(level.AsString().value_or(L""));
                        if (TextOf(each, L"value") == model) break;
                    }
            return levels;
        };
        std::vector<std::pair<std::wstring, std::wstring>> names, levels{ { L"", Strings::Get(L"EffortOwn") } };
        for (auto const& each : models->Items()) names.push_back({ TextOf(each, L"value"), TextOf(each, L"name") });
        if (std::none_of(names.begin(), names.end(), [](auto const& each) { return each.first == L"sonnet"; })) names.push_back({ L"sonnet", L"Sonnet" });
        for (auto const& level : levelsOf(now.Model)) levels.push_back({ level, Strings::Effort(level) });

        StackPanel both;
        both.Orientation(Orientation::Horizontal);
        both.Spacing(12);
        both.Margin(Thickness{ 0, 8, 0, 0 });
        // Another model keeps the effort if it has it.
        both.Children().Append(ChoiceBox(id, L"ModelForChores", names, now.Model, [this, levelsOf](std::wstring const& model)
        {
            auto effort = m_services->Settings.Chore().Effort;
            auto has = levelsOf(model);
            if (std::find(has.begin(), has.end(), effort) == has.end()) effort.clear();
            auto& chosen = m_services->Settings.ChoreModel;
            chosen = { model, effort };
            if (chosen == ::Agentur::Core::AppSettings::ChoreDefault()) chosen = {};
        }));
        // A key of its own: the focus comes back to this one, not the one above.
        if (levels.size() > 1) both.Children().Append(ChoiceBox(id, L"ChoreEffort", levels, now.Effort, [this](std::wstring const& level)
        {
            auto& chosen = m_services->Settings.ChoreModel;
            chosen = { m_services->Settings.Chore().Model, level };
            if (chosen == ::Agentur::Core::AppSettings::ChoreDefault()) chosen = {};
        }));
        where.Children().Append(both);
    }

    ComboBox MainWindow::ChoiceBox(std::wstring const& id, wchar_t const* title, std::vector<std::pair<std::wstring, std::wstring>> choices, std::wstring const& now,
                                   std::function<void(std::wstring const&)> choose)
    {
        // One that the agent has no more is still what is chosen.
        if (std::none_of(choices.begin(), choices.end(), [&](auto const& each) { return each.first == now; })) choices.push_back({ now, now });
        ComboBox made;
        made.Header(box_value(Strings::Get(title)));
        made.MinWidth(160);
        Automation::AutomationProperties::SetName(made, Strings::Get(title) + L", " + Agents::Of(id).Names.Agent);
        for (auto const& [value, name] : choices)
        {
            made.Items().Append(box_value(name));
            if (value == now) made.SelectedIndex(static_cast<int>(made.Items().Size()) - 1);
        }
        // The one just chosen in keeps the focus.
        if (m_modelsFocus == id + title)
        {
            m_modelsFocus.clear();
            made.Loaded([](IInspectable const& sender, auto&&) { sender.as<ComboBox>().Focus(FocusState::Programmatic); });
        }
        made.SelectionChanged([this, choices, choose = std::move(choose), focus = id + title](IInspectable const& sender, auto&&)
        {
            auto at = sender.as<ComboBox>().SelectedIndex();
            if (at < 0) return;
            // After the list has closed: this one is drawn again.
            DispatcherQueue().TryEnqueue([weak = get_weak(), choose, focus, value = choices[at].first]
            {
                auto self = weak.get();
                if (!self) return;
                choose(value);
                self->m_modelsFocus = focus;
                self->m_services->SaveSettings();
                self->m_services->SettingsChanged();
            });
        });
        return made;
    }

    void MainWindow::AddModes(StackPanel const& where, Value const& agent)
    {
        auto id = TextOf(agent, L"id");
        auto modes = agent.Find(L"modes");
        if (!modes || modes->Items().size() < 2) return;
        auto found = m_services->Settings.Modes.find(id);
        auto chosen = found == m_services->Settings.Modes.end() ? ::Agentur::Core::AppSettings::ModeChoice{} : found->second;

        // A new one starts as the agent's default when nothing is chosen, so that is the default mode's place;
        // one taken up again is as it was left.
        std::vector<std::pair<std::wstring, std::wstring>> fresh, continued{ { L"", Strings::Get(L"ModeAsLeft") } };
        for (auto const& each : modes->Items())
        {
            auto value = TextOf(each, L"value");
            auto name = Strings::Mode(value, TextOf(each, L"name"));
            fresh.push_back({ value == L"default" ? L"" : value, name });
            continued.push_back({ value, name });
        }
        if (std::none_of(fresh.begin(), fresh.end(), [](auto const& each) { return each.first.empty(); })) fresh.insert(fresh.begin(), { L"", Strings::Get(L"ModeAgentDefault") });
        // One the agent does not offer now, as with another model, is still what is chosen.
        for (auto [list, now] : { std::pair{ &fresh, &chosen.New }, std::pair{ &continued, &chosen.Continued } })
            if (std::none_of(list->begin(), list->end(), [&](auto const& each) { return each.first == *now; })) list->push_back({ *now, Strings::Mode(*now) });

        auto put = [this, id](auto change)
        {
            return [this, id, change](std::wstring const& mode)
            {
                auto& all = m_services->Settings.Modes;
                change(all[id], mode);
                if (all[id] == ::Agentur::Core::AppSettings::ModeChoice{}) all.erase(id);
            };
        };
        StackPanel both;
        both.Orientation(Orientation::Horizontal);
        both.Spacing(12);
        both.Margin(Thickness{ 0, 8, 0, 0 });
        both.Children().Append(ChoiceBox(id, L"ModesForNew", fresh, chosen.New, put([](auto& choice, std::wstring const& mode) { choice.New = mode; })));
        both.Children().Append(ChoiceBox(id, L"ModesContinued", continued, chosen.Continued, put([](auto& choice, std::wstring const& mode) { choice.Continued = mode; })));
        where.Children().Append(both);
    }

    void MainWindow::ChooseProgram(std::wstring const& id)
    {
        auto const& agent = Agents::Of(id);
        wchar_t path[1024]{};
        auto filter = agent.Program + L'\0' + agent.Program + L'\0' + L'\0';
        OPENFILENAMEW dialog{ sizeof(dialog) };
        dialog.hwndOwner = Microsoft::UI::GetWindowFromWindowId(AppWindow().Id());
        dialog.lpstrFilter = filter.c_str();
        dialog.lpstrFile = path;
        dialog.nMaxFile = ARRAYSIZE(path);
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
        if (!GetOpenFileNameW(&dialog)) return;
        m_services->Settings.Programs[id] = path;
        m_services->SaveSettings();
        Ask(Link::Type::LookAtAgents);
    }

    fire_and_forget MainWindow::KeyAsync(std::wstring id)
    {
        if (m_asking) co_return;
        m_asking = true;
        auto strong = get_strong();
        TextBlock about;
        about.Text(Strings::Format(L"KeyText", { Agents::Of(id).Names.Agent }));
        about.TextWrapping(TextWrapping::Wrap);
        PasswordBox key;
        key.Header(box_value(Strings::Get(L"KeyHeader")));
        InfoBar problem;
        problem.Severity(InfoBarSeverity::Error);
        problem.IsClosable(false);
        problem.Message(Strings::Get(L"KeyFailed"));
        StackPanel all;
        all.Spacing(16);
        all.Children().Append(about);
        all.Children().Append(key);
        all.Children().Append(problem);
        ContentDialog dialog;
        dialog.XamlRoot(Root().XamlRoot());
        dialog.RequestedTheme(Root().ActualTheme());
        dialog.Title(box_value(Strings::Get(L"KeyTitle")));
        dialog.Content(all);
        dialog.PrimaryButtonText(Strings::Get(L"KeySave"));
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Primary);
        dialog.IsPrimaryButtonEnabled(false);
        // Copied from a page, it often has a space or a line ending with it.
        auto written = [key]
        {
            std::wstring text(key.Password());
            std::erase_if(text, [](wchar_t c) { return iswspace(c) != 0; });
            return text;
        };
        key.PasswordChanged([dialog, written](auto&&, auto&&) { dialog.IsPrimaryButtonEnabled(!written().empty()); });
        dialog.PrimaryButtonClick([this, written, problem, id](auto&&, ContentDialogButtonClickEventArgs const& e)
        {
            // It goes to Windows from here, and not through a message.
            if (Credentials::Save(id, written())) return Ask(Link::Type::SetUpAgent, { { L"agent", id }, { L"what", L"key" } });
            problem.IsOpen(true);
            e.Cancel(true);
        });
        co_await dialog.ShowAsync();
        key.Password(L"");
        m_asking = false;
    }

    fire_and_forget MainWindow::OnDeleteStored(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_asking || !m_services) co_return;
        m_asking = true;
        auto strong = get_strong();
        TextBlock about;
        about.Text(Strings::Get(L"DeleteText"));
        about.TextWrapping(TextWrapping::Wrap);
        ContentDialog dialog;
        dialog.XamlRoot(Root().XamlRoot());
        dialog.RequestedTheme(Root().ActualTheme());
        dialog.Title(box_value(Strings::Get(L"DeleteTitle")));
        dialog.Content(about);
        dialog.PrimaryButtonText(Strings::Get(L"DeleteYes"));
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Close);
        auto chosen = co_await dialog.ShowAsync();
        m_asking = false;
        if (chosen == ContentDialogResult::Primary) Ask(Link::Type::DeleteStored);
    }
}
