#pragma once

/// Checks run from the command line, without a window, that write what they
/// found to probe.txt beside the exe and exit. They run beside the user's own
/// Agentur.
namespace Agentur::Probes
{
    /// --probe-agents: which agents are installed, and Claude Code's answer
    /// to a handshake. No prompt is sent, so nothing is used of a plan.
    int RunAgentsProbe();

    /// --probe-link: how fast Link carries what four chats stream at once,
    /// from another process (the same exe, --probe-link=<window>).
    int RunLinkProbe();
    int RunLinkSender(std::wstring const& target);

    /// --probe-appdata: run inside the Store package, starts a program that
    /// starts another, each writing a file under %LOCALAPPDATA%: once inside
    /// the package and once outside. tools\probe-package.ps1 looks where the
    /// files went.
    int RunAppDataProbe();

    /// --probe-panel=<folder>: pictures of the taskbar panel, with invented
    /// conversations. --probe-panel-window=<folder>: the real window, opened
    /// without taking the focus.
    int RunPanelProbe(std::wstring const& folder);
    int RunPanelWindowProbe(std::wstring const& folder);
}
