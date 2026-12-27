# Agentur

A Windows app for conversations with coding agents: Claude and GitHub Copilot,
side by side, in the style of Windows Settings. It runs the command-line tools
already installed on the PC.

In development. The current version holds conversations with Claude and GitHub
Copilot, and shows the projects you add. Those started elsewhere in them with Claude Code or Copilot CLI on the
same PC are there too, to read, search and go on with. Up to three can be pinned to a board beside the one that is open.
It shows which files have changed and by how much, but leaves the Git work to the agents,
and can give a conversation a worktree of its own.
Tasks that a project keeps as [Backlog.md](https://github.com/MrLesk/Backlog.md) files are on the project's page, where a
conversation can be started from one, with its history, its conversations and how many tokens it has used.
It shows how much of the PC each project takes, and can limit it. What needs an
answer is in a panel by the tray icon, a shortcut opens a small chat from anywhere,
and a conversation with Claude can be followed on the phone through Claude's own app.

- [DESIGN.md](DESIGN.md): what is being built and how, with the milestones

MIT licensed, see [LICENSE](LICENSE).

## Building

Needs Visual Studio 2026 with the *Desktop development with C++* workload and
the *Windows App SDK C++* component.

```powershell
.\build.ps1                               # Debug x64, runs the tests
.\build.ps1 -Configuration Release -Platform ARM64
.\build.ps1 -Zip                          # Release build plus a zip
.\build.ps1 -Installer                    # Release build plus a per-user setup program
.\build.ps1 -Store                        # Release build plus an MSIX for the Microsoft Store
```

Output: `build\<Platform>\<Configuration>\Agentur\Agentur.exe`.

With `-SkipBuild` the last three only pack what is already built. The Store package, its texts and pictures are described in
[packaging/store](packaging/store/README.md), and the website in [site](site/README.md).

`build\x64\Debug\Agentur.Tests.exe Session` runs only the tests with *Session* in
their names, and `-Session` all the others, so that a run can be split in parts.

Strings are kept in one table, `src\Agentur\Strings\strings.csv`;
`tools\strings.ps1` (run by the build) generates the `.resw` files from it.

## Switches

| Switch | Effect |
| --- | --- |
| `--settings` | Opens the main window on Settings |
| `--theme=dark\|light` | Overrides the app theme |
| `--lang=sv` | Overrides the display language |
| `--text=1.5` | Overrides Windows' text size, in the chat only |
| `--quit` | Ends the running Agentur |
| `--probe-agents` | Finds the agents' tools and shakes hands with Claude Code, without sending a prompt |
| `--background` | Starts with only the tray icon |
| `--probe-panel=<folder>` | Writes pictures of the panel by the tray icon, with invented conversations, to the folder |
| `--probe-panel-window=<folder>` | Opens the panel itself for a moment and writes a picture of the screen where it is |
| `--probe-link` | Measures the messages between the two processes |
| `--fake-agent=<recording>` | Plays a recording from `tests\transcripts` instead of starting an agent. Debug builds only |
| `--probe-chat=<folder>` | Debug builds only. Runs one conversation by itself, answers its cards, and writes pictures and the page's text to the folder. **It allows whatever is asked**, so use it with `--probe-folder=<scratch folder>` |
| `--probe-say=<steps>` | What `--probe-chat` writes; the steps are described in `ChatProbe.h` |
| `--probe-words=<text>` | Answers the first card with these words |

`tools\record-claude.mjs` makes the recordings again, with the signed-in Claude
account, and removes personal details from them.

The first two probes write `probe.txt` beside the exe. A log of what the processes did is
in `trace.txt` in the same folder. Setting `AGENTUR_DATA` to a folder keeps
settings and conversations there instead of in `%LOCALAPPDATA%\Agentur`, and lets that
one run beside the usual one.

`tools\probe-package.ps1` installs a temporary package, checks where programs
started from it write their files, and removes it again.
