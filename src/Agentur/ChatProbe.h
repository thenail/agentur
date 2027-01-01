#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "MainWindow.xaml.h"

namespace Agentur
{
    /// --probe-chat=folder: runs one conversation by itself, for looking at
    /// the chat without anyone at the keyboard. It writes --probe-say, or a
    /// word when --fake-agent plays a recording, in --probe-folder; answers
    /// each card in the page's own code after photographing it; and ends the
    /// app. The folder gets NN-<what>.png of the page and page.txt, all the
    /// text on it with every line opened.
    ///
    /// box:<message> as the first step is written in the box and sent before
    /// there is a folder, which is then chosen.
    ///
    /// --probe-say takes several steps, with | between them, each when the
    /// one before is over: a message; stop:<message> stops the turn after eight
    /// seconds; task:<message> stops its background task after eight;
    /// menu:<seconds> shows the
    /// models; pace:<seconds> opens the graph of how fast it writes;
    /// agents:<seconds> opens the list of sub-agents at work, and photographs it and the message box;
    /// pane:<seconds> presses the pane button;
    /// open:<title> shows a conversation; search:<text> searches, and after
    /// two seconds opens the first found; top:<seconds> scrolls up;
    /// copy:<seconds> goes on in a copy of the one shown; draft:<text> writes
    /// without sending; rename:<title>, pin: and hide: change the one shown;
    /// open:*settings shows Settings; theme:<part of a file's name> chooses that
    /// theme there, or midnight or daylight, and Windows' own without a name; wait: as the first step leaves what the
    /// window opened with;
    /// agent:<id> has another agent in the empty one;
    /// install:<id> as the first step presses Install on the page to choose an agent: with
    /// AGENTUR_AGENTS set to a file, only the agents named in it count as
    /// installed, it is read again each time they are looked for, and nothing
    /// is really installed;
    /// new:<seconds> New conversation; folder:<path> moves the empty one; mode:<mode>; nextmode: Shift+Tab; modes:<seconds> opens that menu; model:<model>; effort:<level>; and wait:<seconds>. --probe-words=text answers the first
    /// card with those words, as if written in the message box.
    ///
    /// board:<title> pins one to the board; chat:<number>
    /// makes one active; close:<number> closes it; attach:<path> attaches a
    /// file; type:<text> writes and leaves the list after "/" and "@" open;
    /// pick: takes the first in it; send: sends what is in the box;
    /// hotkey:<seconds> opens or hides the quick window; quick:<text> says it there;
    /// frames:<seconds> measures how evenly the chats are drawn.
    /// servers: shows the project's MCP servers, servers:state logs how they are,
    /// server:<0 or 1>,<name> turns one off or on, and look:<name> photographs
    /// the page of lists. terminal: opens a terminal in the project on show,
    /// keys:<text> types in it (~ for Enter), and termtext:<name> writes its
    /// lines; tshow:<number> goes to an open one, from 0; tpin:<number>,<spot> pins it to the board. todo: shows the Tasks page. In the box under it tbox:<text> writes, tkey:<name> presses a key
    /// (ChatPanel::ProbeKey), and tlook:<name> logs what the box shows and
    /// leaves <name>.shoot, for a script that photographs the window. tick:<name> ticks or unticks that file in Changes, tick:* all of them; branch:<name> shows that
    /// branch's commits there, branch: those of the one checked out;
    /// chore:<commit or sync>,<seconds> presses that button in
    /// Changes, and changesshot:<name> writes a picture and the text of it. A step with
    /// + before it does not wait for the one before.
    ///
    /// Trusts the folder it is given, so it is meant to run with AGENTUR_DATA
    /// set to somewhere of its own.
    class ChatProbe
    {
    public:
        static bool Wanted();

        ChatProbe(Services& services, winrt::Agentur::implementation::MainWindow& window);
        void Start();

    private:
        winrt::fire_and_forget Tick();
        /// The graph that pace: opened.
        winrt::Windows::Foundation::IAsyncAction PhotographPace();
        int m_paceShot{ -1 };
        /// The tag and list of sub-agents that agents: opened.
        int m_agentsShot{ -1 };
        /// A part of the window that is not the page, such as a flyout.
        winrt::Windows::Foundation::IAsyncAction PhotographXaml(winrt::Microsoft::UI::Xaml::UIElement view, std::wstring what);
        /// list: the page of lists, not the chat.
        winrt::Windows::Foundation::IAsyncAction Photograph(std::wstring what, bool list = false);

        Services& m_services;
        winrt::Agentur::implementation::MainWindow& m_window;
        /// The active chat, looked up at each tick.
        winrt::com_ptr<winrt::Agentur::implementation::ChatPanel> m_panel;
        bool m_measuring{ false };
        winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer m_timer{ nullptr };
        std::wstring m_out;
        std::wstring m_last;
        int m_pictures{ 0 };
        int m_quiet{ 0 };
        int m_ticks{ 0 };
        std::vector<std::wstring> m_steps;
        size_t m_step{ 0 };
        int m_wait{ 0 };       // ticks before the next step
        int m_stopIn{ -1 };    // ticks before Stop is pressed; -1 is never
        bool m_stopTask{ false };
        std::optional<std::wstring> m_words;
        bool m_busy{ false };
    };
}
