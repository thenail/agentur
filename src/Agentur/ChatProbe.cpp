#include "pch.h"
#include "ChatProbe.h"
#include <winrt/Microsoft.Web.WebView2.Core.h>
#include <winrt/Microsoft.UI.Content.h>
#include <winrt/Microsoft.UI.Interop.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include "CommandLine.h"
#include "Link.h"
#include "Native/Credentials.h"
#include "Trace.h"

using namespace winrt;
using namespace std::chrono_literals;

namespace Agentur
{
    using Core::Json::TextOf;

    namespace
    {
        /// Two minutes, at two looks a second.
        constexpr int MostTicks = 240;

        /// Answers the open card: a choice in each question, then its main
        /// button; the last plan button first, so that both are seen.
        constexpr wchar_t AnswerScript[] = LR"((() => {
            const card = document.querySelector('.card.waiting'); if (!card) return 'none'
            const choice = card.querySelector('.choice input:not(:checked)'); const text = card.querySelector('.choice input[type=text]')
            if (choice && !card.querySelector('.choice input:checked')) { choice.click(); return 'chose' }
            const empty = card.querySelector('[data-choice=accept]:disabled') && [...card.querySelectorAll('.field > input')].find(i => !i.value)
            if (empty) { empty.value = empty.inputMode === 'decimal' ? '5' : 'Some words'; empty.dispatchEvent(new Event('input')); return 'wrote' }
            const button = ['next', 'send', 'approve', 'allow', 'accept', 'decline'].map(c => card.querySelector(`[data-choice=${c}]:not(:disabled)`)).find(Boolean)
            button?.click(); return button ? 'clicked' : 'stuck' })())";

        constexpr wchar_t OpenAllScript[] = LR"((() => {
            for (let i = 0; i < 4; i++) for (const line of document.querySelectorAll('.act:not(.opened) > button.line')) line.click()
            for (const more of document.querySelectorAll('.more, #todo:not([hidden]) > button[aria-expanded=false]')) more.click()
            document.scrollingElement.scrollTop = 0; return document.body.innerText })())";

        constexpr int StopAfter = 16;

        void WriteText(std::wstring const& path, std::string const& text)
        {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return;
            DWORD written = 0;
            WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
            CloseHandle(file);
        }
    }

    bool ChatProbe::Wanted()
    {
#ifdef _DEBUG
        return CommandLine::Value(L"--probe-chat").has_value();
#else
        // It allows whatever the agent asks for.
        return false;
#endif
    }

    ChatProbe::ChatProbe(Services& services, winrt::Agentur::implementation::MainWindow& window)
        : m_services(services), m_window(window), m_panel(window.Panel()), m_out(CommandLine::Value(L"--probe-chat").value_or(L""))
    {
    }

    void ChatProbe::Start()
    {
        CreateDirectoryW(m_out.c_str(), nullptr);
        m_words = CommandLine::Value(L"--probe-words");
        auto script = CommandLine::Value(L"--probe-say").value_or(L"Go");
        for (size_t at = 0; at <= script.size();)
        {
            auto end = (std::min)(script.find(L'|', at), script.size());
            m_steps.push_back(script.substr(at, end - at));
            at = end + 1;
        }
        auto folder = CommandLine::Value(L"--probe-folder").value_or(m_out);
        auto choose = m_panel->BeginIn;
        m_panel->BeginIn = [choose, folder](std::wstring asked) { choose(asked.empty() ? folder : asked); };
        for (auto type : { Link::Type::TrustFolder, Link::Type::NewConversation })
        {
            if (type == Link::Type::NewConversation && (m_steps[0].starts_with(L"box:") || m_steps[0].starts_with(L"open:") || m_steps[0].starts_with(L"search:") || m_steps[0].starts_with(L"wait:") || m_steps[0].starts_with(L"install:"))) break;
            auto message = Link::Make(type);
            message.Set(L"folder", folder);
            m_services.Send(message);
        }
        m_timer = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread().CreateTimer();
        m_timer.Interval(500ms);
        m_timer.Tick([this](auto&&, auto&&) { Tick(); });
        m_timer.Start();
    }

    winrt::Windows::Foundation::IAsyncAction ChatProbe::Photograph(std::wstring what, bool list)
    {
        if (list && !m_window.List()) co_return;
        // There is nothing to photograph in a minimized window, and asking
        // for it never ends.
        if (auto root = m_panel->XamlRoot())
            if (IsIconic(Microsoft::UI::GetWindowFromWindowId(root.ContentIslandEnvironment().AppWindowId()))) co_return;
        using namespace winrt::Windows::Storage;
        wchar_t name[16];
        swprintf_s(name, L"%02d-", ++m_pictures);
        auto folder = co_await StorageFolder::GetFolderFromPathAsync(m_out);
        auto file = co_await folder.CreateFileAsync(name + what + L".png", CreationCollisionOption::ReplaceExisting);
        auto stream = co_await file.OpenAsync(FileAccessMode::ReadWrite);
        co_await (list ? m_window.List()->View() : m_panel->View()).CoreWebView2().CapturePreviewAsync(
            winrt::Microsoft::Web::WebView2::Core::CoreWebView2CapturePreviewImageFormat::Png, stream);
        stream.Close();
    }

    winrt::Windows::Foundation::IAsyncAction ChatProbe::PhotographPace() { co_await PhotographXaml(m_panel->PaceView(), L"pace"); }

    winrt::Windows::Foundation::IAsyncAction ChatProbe::PhotographXaml(winrt::Microsoft::UI::Xaml::UIElement view, std::wstring what)
    {
        // A flyout is not in the page, so it is drawn by itself.
        using namespace winrt::Windows::Storage;
        using namespace winrt::Windows::Graphics::Imaging;
        if (!view || view.XamlRoot() == nullptr) co_return;
        winrt::Microsoft::UI::Xaml::Media::Imaging::RenderTargetBitmap bitmap;
        co_await bitmap.RenderAsync(view);
        auto pixels = co_await bitmap.GetPixelsAsync();
        wchar_t name[16];
        swprintf_s(name, L"%02d-", ++m_pictures);
        auto folder = co_await StorageFolder::GetFolderFromPathAsync(m_out);
        auto file = co_await folder.CreateFileAsync(name + what + L".png", CreationCollisionOption::ReplaceExisting);
        auto stream = co_await file.OpenAsync(FileAccessMode::ReadWrite);
        auto encoder = co_await BitmapEncoder::CreateAsync(BitmapEncoder::PngEncoderId(), stream);
        winrt::com_array<uint8_t> bytes(pixels.Length());
        auto reader = winrt::Windows::Storage::Streams::DataReader::FromBuffer(pixels);
        reader.ReadBytes(bytes);
        encoder.SetPixelData(BitmapPixelFormat::Bgra8, BitmapAlphaMode::Premultiplied, bitmap.PixelWidth(), bitmap.PixelHeight(), 96, 96, bytes);
        co_await encoder.FlushAsync();
        stream.Close();
    }

    fire_and_forget ChatProbe::Tick()
    {
        if (!m_busy) m_panel = m_window.Panel();
        if (m_step == 0 && m_steps[0].starts_with(L"box:") && m_panel->PageReady() && ++m_ticks == 8)
        {
            ++m_step;
            m_panel->Write(m_steps[0].substr(4));
        }
        // On the page to choose an agent there may be no conversation yet.
        if (m_step == 0 && m_steps[0].starts_with(L"install:"))
        {
            if (m_panel->PageReady() && ++m_ticks == 20)
            {
                ++m_step;
                m_panel->Install(m_steps[0].substr(8));
            }
            co_return;
        }
        if (m_busy || !m_panel->PageReady() || (m_step == 0 && m_steps[0].starts_with(L"box:")) || m_services.Conversations.empty()) co_return;
        m_busy = true;
        try
        {
            auto shown = std::find_if(m_services.Conversations.begin(), m_services.Conversations.end(), [&](auto const& c) { return TextOf(c, L"id") == m_panel->Id(); });
            auto status = shown == m_services.Conversations.end() ? m_services.Conversations.back() : *shown;
            auto id = TextOf(status, L"id"), state = TextOf(status, L"state");
            bool tasks = false;
            for (auto const& [name, item] : m_panel->Items())
                tasks = tasks || (item.Kind == Core::Chat::Kind::Task && item.State == Core::Chat::State::Running);
            bool busy = std::any_of(m_services.Conversations.begin(), m_services.Conversations.end(), [](auto const& c)
            {
                auto state = TextOf(c, L"state");
                return state != L"idle" && state != L"background";
            });
            m_quiet = !busy && !tasks ? m_quiet + 1 : 0;

            auto tell = [&](wchar_t const* type, wchar_t const* name, Core::Json::Value value)
            {
                auto message = Link::Make(type);
                message.Set(L"id", id);
                if (name) message.Set(name, std::move(value));
                m_services.Send(message);
            };
            auto view = m_panel->View().CoreWebView2();
            if (m_paceShot > 0 && --m_paceShot == 0) co_await PhotographPace();
            if (m_agentsShot > 0 && --m_agentsShot == 0)
            {
                co_await PhotographXaml(m_panel->BoxView(), L"agents-tag");
                co_await PhotographXaml(m_panel->SubAgentsView(), L"agents");
            }
            if (m_wait > 0) --m_wait;
            else if (std::exchange(m_measuring, false))
                for (auto const& each : m_window.Panels())
                    Trace::Log(L"probe: frames " + std::wstring(co_await each->View().CoreWebView2().ExecuteScriptAsync(
                        L"(() => { const f = __frames.slice(1).sort((a, b) => a - b); __measure = false; return `${f.length} in ${Math.round(f.reduce((a, b) => a + b, 0))} ms, half within ${f[f.length >> 1]?.toFixed(1)}, 99 % ${f[Math.floor(f.length * .99)]?.toFixed(1)}, slowest ${f.at(-1)?.toFixed(1)}, over 50 ms: ${f.filter((x) => x > 50).length}, text ${list.innerText.length}` })()")));
            else if (m_step < m_steps.size() && (m_step == 0 || m_quiet >= 5 || m_steps[m_step].starts_with(L"+")))
            {
                auto step = m_steps[m_step++];
                if (step.starts_with(L"+")) step.erase(0, 1);
                bool letGo = step.starts_with(L"drop:");
                auto is = [&](std::wstring_view kind)
                {
                    if (!step.starts_with(kind)) return false;
                    step.erase(0, kind.size());
                    return true;
                };
                m_quiet = m_ticks = 0;
                if (is(L"board:"))
                {
                    for (auto const& each : m_services.Conversations)
                        if (TextOf(each, L"title").find(step) != std::wstring::npos)
                        {
                            m_window.PinToBoard(TextOf(each, L"id"));
                            break;
                        }
                    m_wait = 4;
                }
                else if (is(L"chat:")) m_window.Choose(static_cast<size_t>(_wtoi(step.c_str()) - 1));
                else if (is(L"close:"))
                {
                    m_window.ClosePanel(static_cast<size_t>(_wtoi(step.c_str()) - 1));
                    m_wait = 2;
                }
                else if (is(L"attach:"))
                {
                    m_panel->AttachAsync({ step });
                    m_wait = 3;
                }
                else if (is(L"type:"))
                {
                    m_panel->FocusComposer();
                    m_panel->WriteDraft(step);
                    m_wait = 6;
                }
                else if (is(L"pick:"))
                {
                    m_panel->Pick();
                    m_wait = 2;
                }
                else if (is(L"send:"))
                {
                    m_panel->Submit();
                    m_wait = 2;
                }
                else if (is(L"frames:"))
                {
                    for (auto const& each : m_window.Panels())
                        co_await each->View().CoreWebView2().ExecuteScriptAsync(L"window.__frames = []; window.__measure = true; { let last = performance.now(); const step = (now) => { __frames.push(now - last); last = now; if (__measure) requestAnimationFrame(step) }; requestAnimationFrame(step) } 0");
                    m_measuring = true;
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"changes:"))
                {
                    // changes:<seconds> of the chat on show; changes:*<folder> of a project.
                    m_window.ToggleChanges(step.starts_with(L"*") ? step.substr(1) : std::wstring());
                    m_wait = step.starts_with(L"*") ? 6 : 2 * _wtoi(step.c_str());
                }
                else if (is(L"change:"))
                {
                    // change:<number> of the chat's changes, opened as in an editor.
                    co_await m_panel->View().CoreWebView2().ExecuteScriptAsync(L"[...document.querySelectorAll('.line[aria-haspopup=dialog]')][" + std::to_wstring(_wtoi(step.c_str()) - 1) + L"]?.click()");
                    m_wait = 4;
                }
                else if (is(L"unfold:"))
                {
                    // The row with this in it.
                    if (m_window.Changes())
                        co_await m_window.Changes()->View().CoreWebView2().ExecuteScriptAsync(L"[...document.querySelectorAll('.row')].find((r) => r.innerText.includes(" + Core::Json::WriteCompact(Core::Json::Value(step)) + L"))?.querySelector('button').click()");
                    m_wait = 6;
                }
                else if (is(L"tick:"))
                {
                    // The box of the file with this in it, or of all with *.
                    if (m_window.Changes())
                        co_await m_window.Changes()->View().CoreWebView2().ExecuteScriptAsync(step == L"*" ? std::wstring(L"document.querySelector('.sum .pick')?.click()")
                            : L"[...document.querySelectorAll('.row')].find((r) => r.innerText.includes(" + Core::Json::WriteCompact(Core::Json::Value(step)) + L"))?.querySelector('.pick')?.click()");
                    m_wait = 2;
                }
                else if (is(L"branch:"))
                {
                    // branch:<name> shows that branch's commits in Changes; branch: the one checked out.
                    if (m_window.Changes())
                        co_await m_window.Changes()->View().CoreWebView2().ExecuteScriptAsync(L"{ const s = document.querySelector('#pastHead .branch'); if (s) { s.value = " + Core::Json::WriteCompact(Core::Json::Value(step)) + L"; s.dispatchEvent(new Event('change')) } }");
                    m_wait = 4;
                }
                else if (is(L"whole:"))
                {
                    // whole:<name of a file on the list>, opened as with a click on it.
                    if (m_window.Changes())
                        co_await m_window.Changes()->View().CoreWebView2().ExecuteScriptAsync(L"[...document.querySelectorAll('.row a.name')].find((a) => a.innerText.includes(" + Core::Json::WriteCompact(Core::Json::Value(step)) + L"))?.click()");
                    m_wait = 6;
                }
                else if (is(L"shut:"))
                {
                    if (m_window.Changes())
                        co_await m_window.Changes()->View().CoreWebView2().ExecuteScriptAsync(L"document.querySelector('.viewer .shut')?.click()");
                    m_wait = 4;
                }
                else if (is(L"chore:"))
                {
                    // chore:<commit or sync>,<seconds> presses that button in Changes, and waits.
                    auto comma = step.find(L',');
                    auto what = step.substr(0, comma);
                    if (m_window.Changes())
                        co_await m_window.Changes()->View().CoreWebView2().ExecuteScriptAsync(L"document.querySelector('[data-key=\"b" + what + L"\"]')?.click()");
                    m_wait = comma == std::wstring::npos ? 6 : 2 * _wtoi(step.c_str() + comma + 1);
                }
                else if (is(L"changesshot:"))
                {
                    // changesshot:<name> writes <name>.png and <name>.txt of the Changes page.
                    if (auto changes = m_window.Changes())
                    {
                        using namespace winrt::Windows::Storage;
                        auto folder = co_await StorageFolder::GetFolderFromPathAsync(m_out);
                        auto file = co_await folder.CreateFileAsync(step + L".png", CreationCollisionOption::ReplaceExisting);
                        auto stream = co_await file.OpenAsync(FileAccessMode::ReadWrite);
                        co_await changes->View().CoreWebView2().CapturePreviewAsync(winrt::Microsoft::Web::WebView2::Core::CoreWebView2CapturePreviewImageFormat::Png, stream);
                        stream.Close();
                        auto text = Core::Json::Parse(std::wstring(co_await changes->View().CoreWebView2().ExecuteScriptAsync(L"document.body.innerText")));
                        WriteText(m_out + L"\\" + step + L".txt", Core::Json::ToUtf8(text ? text->AsString().value_or(L"") : L""));
                    }
                    m_wait = 2;
                }
                else if (is(L"back:"))
                {
                    m_window.GoBack();
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"permissions:"))
                {
                    m_window.ShowPermissions();
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"press:"))
                {
                    // press:<project id> <open: 1 or 0>, as a click on its row.
                    m_window.PressProject(_wtoi(step.c_str()), step.ends_with(L" 1"));
                    m_wait = 8;
                }
                else if (is(L"over:"))
                {
                    // over:<title>, the pointer on that conversation on the left.
                    for (auto const& each : m_services.Conversations)
                        if (Core::Json::TextOf(each, L"title") == step) for (auto place : { L"", L":unread" }) m_window.PointAt(L"1:" + Core::Json::TextOf(each, L"id") + place, true);
                    m_wait = 2;
                }
                else if (is(L"tool:"))
                {
                    // tool:<number>, of the small buttons on the lines, from the start.
                    if (m_window.List())
                        co_await m_window.List()->View().CoreWebView2().ExecuteScriptAsync(L"document.querySelectorAll('.tools button')[" + std::to_wstring(_wtoi(step.c_str())) + L"]?.click()");
                    m_wait = 8;
                }
                else if (is(L"part:"))
                {
                    // part:<number>, the tab of a project's page, from the start.
                    if (m_window.List())
                        co_await m_window.List()->View().CoreWebView2().ExecuteScriptAsync(L"document.querySelectorAll('.tabs button')[" + std::to_wstring(_wtoi(step.c_str())) + L"].click()");
                    m_wait = 8;
                }
                else if (is(L"minute:"))
                {
                    // minute:<card> <seconds ago>, pointed at on the resource use page.
                    m_window.PointAtMinute(_wtoi(step.c_str()), _wtoi(step.substr(2).c_str()));
                    m_wait = 2;
                }
                else if (is(L"action:"))
                {
                    // The button above the lines.
                    if (m_window.List()) co_await m_window.List()->View().CoreWebView2().ExecuteScriptAsync(L"document.querySelector('.periods button')?.click()");
                    m_wait = 8;
                }
                else if (is(L"day:"))
                {
                    // day:<number>, pointed at in the graph; from the end.
                    if (m_window.List())
                        co_await m_window.List()->View().CoreWebView2().ExecuteScriptAsync(L"[...document.querySelectorAll('.at')].at(-" + std::to_wstring(_wtoi(step.c_str())) + L").dispatchEvent(new MouseEvent('mouseenter'))");
                    m_wait = 4;
                }
                else if (is(L"cpu:"))
                {
                    // cpu:<number>, written in the first box of the project's page.
                    if (m_window.List())
                        co_await m_window.List()->View().CoreWebView2().ExecuteScriptAsync(L"(() => { const box = document.querySelector('.limit input'); box.focus(); box.value = " + std::to_wstring(_wtoi(step.c_str())) + L"; box.dispatchEvent(new Event('change')); box.blur() })()");
                    m_wait = 6;
                }
                else if (is(L"tokens:"))
                {
                    m_window.ShowTokens({}, _wtoi(step.c_str()));
                    m_wait = 8;
                }
                else if (is(L"line:"))
                {
                    // On either of these: the line with this in it.
                    if (m_window.List())
                        co_await m_window.List()->View().CoreWebView2().ExecuteScriptAsync(L"[...document.querySelectorAll('.row')].find((r) => r.innerText.includes(" + Core::Json::WriteCompact(Core::Json::Value(step)) + L"))?.querySelector('button').click()");
                    m_wait = 4;
                }
                else if (is(L"under:"))
                {
                    // under:button or under:a, of the first line that is open.
                    if (m_window.List()) co_await m_window.List()->View().CoreWebView2().ExecuteScriptAsync(L"document.querySelector('.foot " + step + L"')?.click()");
                    m_wait = 8;
                }
                else if (is(L"with:"))
                {
                    m_window.ContinueWith(m_panel->Id(), step);
                    m_wait = 8;
                }
                else if (is(L"copyname:"))
                {
                    // A working copy of the project on show.
                    for (auto const& each : m_services.Conversations)
                        if (Core::Json::TextOf(each, L"id") == m_panel->Id()) m_window.NewCopyAsync(Core::Json::TextOf(each, L"folder"), step);
                    m_wait = 12;
                }
                else if (is(L"askcopy:"))
                {
                    for (auto const& each : m_services.Conversations)
                        if (Core::Json::TextOf(each, L"id") == m_panel->Id()) m_window.NewCopyAsync(Core::Json::TextOf(each, L"folder"));
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"dropcopy:"))
                {
                    // As if the user had read what is lost and pressed Remove: dropcopy:branch takes the branch too,
                    // and dropcopy:stale has read what is no longer so.
                    m_services.WorktreeAnswered.Add([this, id, stale = step == L"stale", branch = step == L"branch"](Core::Json::Value const& answer)
                    {
                        Trace::Log(L"probe: worktree " + TextOf(answer, L"what") + L" " + TextOf(answer, L"problem"));
                        if (TextOf(answer, L"what") != L"checked") return;
                        auto message = Link::Make(Link::Type::RemoveWorktree);
                        message.Set(L"id", id);
                        message.Set(L"branch", branch);
                        message.Set(L"seen", stale ? std::wstring(L"before") : TextOf(answer, L"seen"));
                        m_services.Send(message);
                    });
                    tell(Link::Type::CheckWorktree, nullptr, {});
                    m_wait = 16;
                }
                else if (is(L"removecopy:"))
                {
                    m_window.RemoveCopyAsync(m_panel->Id());
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"model:")) tell(Link::Type::SetModel, L"model", step);
                else if (is(L"effort:")) tell(Link::Type::SetEffort, L"effort", step);
                else if (is(L"mode:")) tell(Link::Type::SetMode, L"mode", step);
                else if (is(L"nextmode:")) m_panel->NextMode();
                else if (is(L"modes:"))
                {
                    m_panel->OpenModes();
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"agent:"))
                {
                    auto message = Link::Make(Link::Type::NewConversation);
                    message.Set(L"agent", step);
                    m_services.Send(message);
                    m_wait = 6;
                }
                else if (is(L"agents:"))
                {
                    m_panel->OpenSubAgents();
                    m_wait = 2 * _wtoi(step.c_str());
                    m_agentsShot = m_wait - 1;
                }
                else if (is(L"pace:"))
                {
                    m_panel->OpenPace();
                    m_wait = 2 * _wtoi(step.c_str());
                    m_paceShot = m_wait - 1;
                }
                else if (is(L"menu:"))
                {
                    m_panel->OpenModels();
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"new:"))
                {
                    m_window.NewHere();
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"folder:"))
                {
                    m_panel->BeginIn(step);
                    m_wait = 6;
                }
                else if (is(L"drag:") || is(L"drop:"))
                {
                    // drag:<title>,<x>,<y> holds it there; drop: lets go too.
                    auto second = step.rfind(L','), first = step.rfind(L',', second - 1);
                    m_window.ProbeDrag(step.substr(0, first), static_cast<float>(_wtoi(step.c_str() + first + 1)), static_cast<float>(_wtoi(step.c_str() + second + 1)), letGo);
                    m_wait = 6;
                }
                else if (is(L"add:"))
                {
                    m_window.AddProject(step);
                    m_wait = 6;
                }
                else if (is(L"pane:"))
                {
                    m_window.OnPaneToggle(nullptr, nullptr);
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"open:"))
                {
                    m_window.OpenTitled(step);
                    m_wait = 4;
                }
                else if (is(L"search:"))
                {
                    m_window.SearchFor(step);
                    m_wait = 8;
                }
                else if (is(L"copy:"))
                {
                    tell(Link::Type::Copy, nullptr, {});
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"top:"))
                {
                    co_await view.ExecuteScriptAsync(L"document.scrollingElement.scrollTop = 0");
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"plan:"))
                {
                    // plan:<agent>[,week or fix]
                    m_window.ProbePlan(step);
                    m_wait = 4;
                }
                else if (is(L"draft:"))
                {
                    m_panel->WriteDraft(step);
                    m_wait = 6;
                }
                else if (is(L"limit:"))
                {
                    // limit:<cpu>,<memory>[,full]: for the project on show.
                    auto message = Link::Make(Link::Type::LimitProject);
                    for (auto const& each : m_services.Conversations)
                        if (auto project = each.Find(L"project"); project && Core::Json::TextOf(each, L"id") == m_panel->Id()) message.Set(L"project", *project);
                    message.Set(L"cpuLimit", _wtoi(step.c_str()));
                    message.Set(L"memoryLimit", _wtoi(step.c_str() + step.find(L',') + 1));
                    message.Set(L"fullSpeed", step.ends_with(L",full"));
                    m_services.Send(message);
                    m_wait = 2;
                }
                else if (bool one = step.starts_with(L"server:"); is(L"servers:") || is(L"server:"))
                {
                    // servers: shows the MCP servers of the project on show,
                    // servers:state writes how they are to the log, and
                    // server:<0 or 1>,<name> turns one off or on.
                    long long project = 0;
                    for (auto const& each : m_services.Conversations)
                        if (auto number = each.Find(L"project"); number && Core::Json::TextOf(each, L"id") == m_panel->Id()) project = static_cast<long long>(number->AsNumber().value_or(0));
                    m_window.ProbeServers(project, one ? step : step == L"state" ? L"state" : L"");
                    m_wait = 4;
                }
                else if (is(L"look:"))
                {
                    co_await Photograph(step, true);
                    m_wait = 2;
                }
                else if (is(L"terminal:"))
                {
                    // A terminal in the project on show, which the window then shows.
                    auto message = Link::Make(Link::Type::NewTerminal);
                    for (auto const& each : m_services.Conversations)
                        if (auto project = each.Find(L"project"); project && Core::Json::TextOf(each, L"id") == m_panel->Id()) message.Set(L"project", *project);
                    // An empty chat has none yet.
                    if (auto of = message.Find(L"project"); (!of || !of->AsNumber().value_or(0)) && !m_services.Projects.empty()) message.Set(L"project", static_cast<double>(m_services.Projects.front().Id));
                    m_services.Send(message);
                    m_wait = 8;
                }
                else if (is(L"keys:"))
                {
                    // keys:<text> types it in the terminal on show, as xterm.js sends keys; ~ is Enter.
                    std::wstring keys;
                    for (auto c : step) keys.push_back(c == L'~' ? L'\r' : c);
                    if (auto list = m_window.List())
                        co_await list->View().CoreWebView2().ExecuteScriptAsync(L"shell.term?.input(" + Core::Json::WriteCompact(Core::Json::Value(keys)) + L", true)");
                    m_wait = 6;
                }
                else if (bool writes = is(L"tbox:"); writes || is(L"tkey:"))
                {
                    if (auto panel = m_window.TerminalPanel()) writes ? panel->WriteDraft(step) : panel->ProbeKey(step);
                    m_wait = 2;
                }
                else if (is(L"key:"))
                {
                    // key:up in the box of the chat on show, as tkey: under a terminal.
                    m_panel->ProbeKey(step);
                    m_wait = 2;
                }
                else if (is(L"tshow:"))
                {
                    // tshow:<number> goes to that terminal of those open, from 0.
                    if (auto at = static_cast<size_t>(_wtoi(step.c_str())); at < m_services.Terminals.size()) m_window.ProbeTerminal(Core::Json::TextOf(m_services.Terminals[at], L"id"));
                    m_wait = 6;
                }
                else if (is(L"tpin:"))
                {
                    // tpin:<number>[,<spot>] pins that terminal of all to the board, from 0.
                    auto comma = step.find(L',');
                    if (auto at = static_cast<size_t>(_wtoi(step.c_str())); at < m_services.Terminals.size())
                        m_window.PinToBoard(Core::Json::TextOf(m_services.Terminals[at], L"id"), comma == std::wstring::npos ? std::nullopt : std::optional(static_cast<size_t>(_wtoi(step.substr(comma + 1).c_str()))));
                    m_wait = 8;
                }
                else if (is(L"todo:"))
                {
                    m_window.OnTodo(nullptr, nullptr);
                    m_wait = 6;
                }
                else if (is(L"tdo:"))
                {
                    // tdo:<number>,<what>[,<title>]: closeTerminal, rename, pin, hide, delete or read, for that terminal of all, from 0.
                    auto parts = step.substr(step.find(L',') + 1);
                    auto comma = parts.find(L',');
                    if (auto at = static_cast<size_t>(_wtoi(step.c_str())); at < m_services.Terminals.size())
                    {
                        auto message = Link::Make(parts.substr(0, comma).c_str());
                        message.Set(L"id", Core::Json::TextOf(m_services.Terminals[at], L"id"));
                        message.Set(L"on", true);
                        if (comma != std::wstring::npos) message.Set(L"title", parts.substr(comma + 1));
                        m_services.Send(message);
                    }
                    m_wait = 4;
                }
                else if (is(L"tlook:"))
                {
                    if (auto panel = m_window.TerminalPanel()) Trace::Log(L"probe: " + step + L": " + panel->ProbeShell());
                    WriteText(m_out + L"\\" + step + L".shoot", "");
                    m_wait = 3;
                }
                else if (is(L"termtext:"))
                {
                    // termtext:<name> writes <name>.txt: the lines of the terminal on show.
                    if (auto list = m_window.List())
                    {
                        auto text = Core::Json::Parse(std::wstring(co_await list->View().CoreWebView2().ExecuteScriptAsync(
                            L"(() => { const b = shell.term?.buffer.active; if (!b) return 'no terminal'; const all = [];"
                            L" let coloured = 0; for (let i = 0; i < b.length; i++) { const line = b.getLine(i); all.push(line.translateToString(true));"
                            L" for (let x = 0; x < line.length; x++) if (!line.getCell(x)?.isFgDefault()) coloured++ }"
                            L" const drawn = [...document.querySelectorAll('.xterm-rows span')].filter((s) => getComputedStyle(s).color !== getComputedStyle(shell.box).color).length;"
                            L" return `${shell.term.cols}x${shell.term.rows}, ${coloured} cells coloured, ${drawn} drawn in colour\\n` + all.join('\\n').trimEnd() })()")));
                        WriteText(m_out + L"\\" + step + L".txt", Core::Json::ToUtf8(text ? text->AsString().value_or(L"") : L""));
                    }
                    m_wait = 2;
                }
                else if (is(L"takes:"))
                {
                    // As if the project on show took so much.
                    for (auto const& each : m_services.Conversations)
                        if (auto project = each.Find(L"project"); project && Core::Json::TextOf(each, L"id") == m_panel->Id()) m_services.Takes[static_cast<long long>(project->AsNumber().value_or(0))] = step;
                    m_services.UsageChanged();
                }
                else if (is(L"hotkey:"))
                {
                    // As Windows tells of the shortcut.
                    Trace::Log(L"probe: shortcut");
                    PostMessageW(FindWindowW(L"Agentur.Tray", nullptr), WM_HOTKEY, 1, 0);
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"quick:"))
                {
                    m_services.Quick(step);
                    m_wait = 4;
                }
                else if (is(L"phone:"))
                {
                    // As if it could be reached from the phone.
                    for (auto& each : m_services.Conversations)
                        if (Core::Json::TextOf(each, L"id") == m_panel->Id()) each.Set(L"phone", step);
                    m_services.ConversationChanged(m_panel->Id(), false);
                    m_wait = 2;
                }
                else if (is(L"settings:"))
                {
                    m_window.ShowSettings();
                    m_wait = 2 * _wtoi(step.c_str());
                }
                else if (is(L"size:"))
                {
                    // size:<percent>, chosen in Settings, which are open.
                    auto const& sizes = Core::AppSettings::TextSizes;
                    m_window.TextSizeBox().SelectedIndex(static_cast<int>(std::find(std::begin(sizes), std::end(sizes), _wtoi(step.c_str())) - std::begin(sizes)));
                    m_wait = 4;
                }
                else if (is(L"theme:"))
                {
                    m_services.Settings.Theme.clear();
                    for (auto const& each : Core::WindowsTheme::Installed())
                        if (!step.empty() && each.File.ends_with(L"\\" + step + L".theme")) m_services.Settings.Theme = each.File;
                    for (auto const& each : Core::WindowsTheme::Owns())
                        if (each.File == L"agentur:" + step) m_services.Settings.Theme = each.File;
                    Look::Choose(m_services.Settings.Theme);
                    m_services.SaveSettings();
                    m_services.SettingsChanged();
                    m_wait = 4;
                }
                else if (is(L"key:"))
                {
                    // A pretended one, or none: under a name of the tests' own.
                    step.empty() ? Native::Credentials::Remove(L"claude") : (void)Native::Credentials::Save(L"claude", step);
                    auto message = Link::Make(Link::Type::SetUpAgent);
                    message.Set(L"agent", L"claude");
                    message.Set(L"what", L"key");
                    m_services.Send(message);
                    m_wait = 4;
                }
                else if (is(L"deletestored:"))
                {
                    m_services.Send(Link::Make(Link::Type::DeleteStored));
                    m_wait = 8;
                }
                else if (is(L"now:"))
                {
                    Trace::Log(m_panel->PressSendNow() ? L"probe: send now" : L"probe: no send now");
                    m_wait = 1;
                }
                else if (is(L"halt:")) tell(Link::Type::Stop, nullptr, {});
                else if (is(L"end:")) tell(Link::Type::EndAgent, nullptr, {});
                else if (is(L"rename:")) tell(Link::Type::Rename, L"title", step);
                else if (is(L"pin:")) tell(Link::Type::Pin, L"on", true);
                else if (is(L"hide:")) tell(Link::Type::Hide, L"on", true);
                else if (is(L"delete:")) tell(Link::Type::Delete, nullptr, {});
                else if (is(L"wait:")) m_wait = 2 * _wtoi(step.c_str());
                else
                {
                    m_stopTask = is(L"task:");
                    m_stopIn = m_stopTask || is(L"stop:") ? StopAfter : -1;
                    tell(Link::Type::Say, L"text", step);
                }
            }
            if (m_stopIn >= 0 && (m_stopTask ? tasks : state == L"working") && m_stopIn-- == 0)
            {
                co_await Photograph(L"stopping");
                if (m_stopTask) co_await view.ExecuteScriptAsync(L"document.querySelector('.card:not(.waiting) .button')?.click()");
                else tell(Link::Type::Stop, nullptr, {});
            }
            if (state == L"waiting" && m_words)
            {
                for (auto const& [name, item] : m_panel->Items())
                    if (m_words && item.Kind == Core::Chat::Kind::Request && item.State == Core::Chat::State::Open)
                    {
                        if (item.Name == L"elicitation")
                        {
                            // As the user would: in the message box.
                            m_panel->Write(*std::exchange(m_words, std::nullopt));
                            break;
                        }
                        auto answer = Core::Json::Value::MakeObject();
                        bool plan = item.Name == L"ExitPlanMode";
                        if (plan) answer.Set(L"choice", L"keep");
                        answer.Set(plan ? L"text" : L"response", *m_words);
                        auto message = Link::Make(Link::Type::Answer);
                        message.Set(L"id", id);
                        message.Set(L"item", item.Id);
                        message.Set(L"answer", answer);
                        m_services.Send(message);
                        m_words.reset();
                    }
            }
            else if (state == L"waiting")
            {
                auto card = std::wstring(co_await view.ExecuteScriptAsync(L"document.querySelector('.card.waiting')?.innerText ?? ''"));
                if (card != L"\"\"" && card != m_last)
                {
                    m_last = card;
                    co_await Photograph(L"card");
                }
                auto did = co_await view.ExecuteScriptAsync(AnswerScript);
                Trace::Log(L"probe: card " + std::wstring(did));
            }
            if ((m_quiet >= 5 && !m_wait && !m_measuring && m_step == m_steps.size()) || (!m_wait && ++m_ticks == MostTicks))
            {
                m_timer.Stop();
                co_await Photograph(m_quiet >= 5 ? L"end" : L"timeout");
                auto text = co_await view.ExecuteScriptAsync(OpenAllScript);
                co_await Photograph(L"opened");
                auto plain = Core::Json::Parse(text);
                WriteText(m_out + L"\\page.txt", Core::Json::ToUtf8(plain ? plain->AsString().value_or(L"") : L""));
                m_services.Send(Link::Make(Link::Type::Quit));
            }
        }
        catch (hresult_error const& e)
        {
            Trace::Log(L"probe: " + std::wstring(e.message()));
            if (!m_timer.IsRunning()) m_services.Send(Link::Make(Link::Type::Quit));
        }
        m_busy = false;
    }
}
