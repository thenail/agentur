# Agentur — design

Agentur (Swedish for "agency") is a small Windows app for working with coding
agents. It looks like Windows Settings: a search box at the top, the user's
projects and their ongoing conversations down the left, and the chats on the
right. Agents keep working while the window is closed, and the taskbar panel
shows which of them need an answer.

It starts with two agents, Claude and GitHub Copilot. Agentur does not talk to
their models itself. It runs the official command-line tools the user has
installed and gives them a window.

It follows Kabelpost's design and reuses its code. Where this document says "as in
Kabelpost", Kabelpost's `DESIGN.md` has the details.

## Contents

1. [Goals and non-goals](#1-goals-and-non-goals)
2. [Technology](#2-technology)
3. [Processes](#3-processes)
4. [Solution layout](#4-solution-layout)
5. [Projects, conversations and agents](#5-projects-conversations-and-agents)
6. [Talking to the agents](#6-talking-to-the-agents)
7. [Local store and search](#7-local-store-and-search)
8. [User interface](#8-user-interface)
9. [Taskbar panel and notifications](#9-taskbar-panel-and-notifications)
10. [Permissions](#10-permissions)
11. [Git](#11-git)
12. [Setup and sign-in](#12-setup-and-sign-in)
13. [Security and privacy](#13-security-and-privacy)
14. [Packaging and distribution](#14-packaging-and-distribution)
15. [Milestones](#15-milestones)
16. [Risks to prove early](#16-risks-to-prove-early)

---

## 1. Goals and non-goals

**Goals for v1**

- Start, follow, stop and resume conversations with Claude and GitHub Copilot.
- The left side lists **projects** (folders). Each one expands to its
  conversations, and each conversation shows whether it is working, waiting for
  the user or done.
- One chat on the right by default, and a board where up to three more are pinned beside it.
- Only projects the user has added are listed, so the left side starts empty. Conversations started
  elsewhere in them with the same command-line tools are listed too, and can be resumed.
- Tool calls, commands and file changes are shown so they can be reviewed.
  Files open in the user's own editor.
- Permission requests are answered in the chat or in the taskbar panel.
- Agents keep working when the window is closed.
- A Claude conversation can be followed and answered from the user's phone or
  browser, through Claude Code's own Remote Control (§6).
- Several conversations can work in one project at once. Each agent is told which others work in its folder and what they
  have changed, can send them messages, and commits only its own files. One can also have a git worktree of its own.
- A read-only Git view shows which files have changed, how many, and by how much. The
  agents do the Git work; Agentur has no commit or push buttons (§11).
- One read-only page shows the open tasks of every project, from files the agents keep in each (§8).
- One search box covers every conversation.
- An agent layer that a third agent can be added to without changing the UI.
- Ships in the Microsoft Store (MSIX) and as a per-user installer.
- 19 languages, following the Windows language.

**Not in v1**

- A code editor. Agentur shows changes; it does not edit files.
- Calling model APIs directly, or an agent loop of its own.
- Cloud agents: Claude Code on the web, Copilot's cloud agent.
- Copilot Chat conversations from VS Code. They are kept by VS Code, not by
  Copilot CLI.
- A local AI, or an MCP server of Agentur's own. MCP servers the user has set up
  in the command-line tools work as they do there.
- Agents in WSL or over SSH.
- Interactive pages supplied by MCP servers (MCP Apps), and card plug-ins (§8).
- Changing tasks in Agentur: adding, ticking off, moving. The user asks the agent.
- Git commands for the user to run: staging, committing, pushing, switching branch,
  discarding. The user asks the agent.

## 2. Technology

As in Kabelpost: **C++/WinRT on WinUI 3**, the hybrid CRT from
`Directory.Build.props`, an MSBuild solution (`.slnx`) and a `build.ps1` driver.
Minimum OS: Windows 10 1809, which is also Claude Code's minimum.

| Need | Choice | Licence | Why |
| --- | --- | --- | --- |
| Claude | The user's installed **Claude Code** CLI, newline-delimited JSON over stdio | Anthropic's terms | Brings its own tools, permissions, MCP and sign-in |
| Copilot | The user's installed **Copilot CLI**, [Agent Client Protocol](https://agentclientprotocol.com/protocol/overview) over stdio | GitHub's terms | GitHub's documented way in. In public preview. |
| OpenCode | The user's installed **OpenCode** (`opencode acp`), Agent Client Protocol over stdio | MIT | Open source, needs no registration with anyone to be integrated, and has free models that need no account |
| JSON | Kabelpost's `Json.h/.cpp` | Own | Already exists |
| Storage and search | **SQLite** with FTS5 | Public domain | As in Kabelpost |
| Chat display | **WebView2**, one per open chat, showing Agentur's own page | Windows | Long formatted text, code and diffs, with selection and find |
| Markdown | **[md4c](https://github.com/mity/md4c)** | MIT | Small C parser with no dependencies, covers GitHub's tables and task lists |
| Code colouring | **[highlight.js](https://highlightjs.org/)**, bundled with the page | BSD-3 | Covers the common languages |
| Terminals | **Windows' pseudo console** (ConPTY), drawn by **[xterm.js](https://xtermjs.org/)** bundled with the page | Windows; MIT | What Windows Terminal and VS Code use: a real console, without writing one |
| Diffs | **Own implementation** in Core | — | Small, and testable |
| Git | The user's installed `git.exe` | — | Same answers and settings as the agents get. Needed for the Git view and worktrees; without it the rest works |
| Secrets | **Credential Manager** | Windows | As in Kabelpost |

Considered and rejected:

- **The Claude Agent SDK and the Copilot SDK.** They would mean shipping a Node or
  Python runtime. The SDKs themselves start the same command-line tools.
- **An ACP adapter for Claude**, so both agents spoke one protocol. It is a Node
  package too, and another party between Agentur and Claude Code's updates.

## 3. Processes

Kabelpost's split, without its AI and MCP workers. Both roles are the same
`Agentur.exe`, started with different switches.

```
   ┌───────────────────────────────────────────────┐
   │ Host  (Agentur.exe)              plain Win32  │
   │  • tray icon + badge                          │
   │  • taskbar panel (Direct2D)                   │
   │  • starts, feeds and ends the agents          │
   │  • alone opens the store and the settings     │
   └──▲──────────────────▲──────────────────▲──────┘
      │ Link             │ stdio            │ stdio
      │ (WM_COPYDATA,    │ stream-json      │ ACP
      │  JSON)           │                  │
   ┌──┴───────────────┐ ┌┴───────────────┐ ┌┴───────────────┐
   │ UI  --ui  WinUI 3│ │ claude.exe     │ │ copilot.exe    │
   │ main window      │ │ one per active │ │ one per active │
   │ asks the host    │ │ conversation   │ │ conversation   │
   └──────────────────┘ └────────────────┘ └────────────────┘
```

- **Host** starts with Windows and stays small. It owns the agent processes, so
  closing the window does not disturb them. It turns what they say into
  Agentur's own events (§6), stores those, and passes them to the UI.
- **UI** (`--ui`) starts when the main or the quick window (§8) is opened and exits when neither
  is open. With a shortcut for the quick window one is always waiting, hidden and with the quick window
  made, since starting takes longer than the shortcut should: from 15 seconds after the host started,
  and again after the last one ended. It takes about 70 MB. Its browser starts when the quick window
  is first shown. Without a shortcut nothing waits. What is written and not sent is kept by the host. It
  does not open the store: the host sends it the list, the pages of a conversation as
  they are scrolled to, and what a search found. Everything the user does
  goes to the host as a message: send, stop, allow, deny, rename.
  The browser behind the chat page can outlive the window by up to ten seconds, and a new
  one started meanwhile may never show its page. So the UI waits for the last one it
  started, and ends it after a second.
- **Agents** each run in a job object that ends the whole process tree with the
  host. An agent that crashes ends its own turn only. Its conversation shows the
  error and can be resumed.
  That job is inside one for the project, which is inside one for all agents, so that limits can be set at
  each level (§8, Limits).

**Streaming.** Text arrives in small pieces. The host gathers them and sends the
UI at most 20 updates a second per conversation, and only for conversations on
show. It writes a message to the store when the message is complete, and every
two seconds while it grows.

**When an agent process runs.** Starting one takes seconds: Claude Code's first
answer to an empty handshake took 14 s in one cold measurement. Therefore:

- The process starts when the user begins to type in a conversation, not when
  they press Enter. In an empty chat with a folder it starts at once (§8).
- It is kept for 15 minutes after its last turn, then ended, unless background work is left (below). The next message
  resumes the conversation in a new process. A conversation with Remote Control on
  keeps its process, since the phone has nothing to reach without it.
- At most four conversations work at once by default. Others wait in a queue and
  say so. The limit is a setting.

**Background work and wakeups.** An agent can end its turn with a command or sub-agent still running,
or with a time set to continue. Claude Code then starts a new turn by itself, without a message from the
user. Both live in its process and end with it. Therefore:

- The process is kept while a background task runs or a wakeup is scheduled in it. The 15 minutes start
  when nothing is left. A dev server can keep a process, and its memory, for days; the user sees it on
  the left and can stop it.
- Agentur does not restart a process that has background work. Changing model or effort needs no
  restart (§6). If that stops working, the change waits until the work is done, and the chat says so.
- Which wakeups are left is counted from the `ScheduleWakeup`, `CronCreate` and `CronDelete` calls. A
  schedule that has run and will not run again is not noticed, so such a process may be kept too long,
  but never ended too early.
- A turn the agent starts itself counts towards the limit of four. If all places are taken it waits,
  if Claude Code allows that; otherwise it runs as one more (§16).
- If the process ends anyway, the chat names the tasks and wakeups that were lost. Agentur does not
  start them again by itself.

**Quitting** from the tray while a conversation can be reached from the phone, or while agents are working, or have background work, asks first, and names the
conversations, tasks and wakeups that would end. Restarting the PC ends them too.
A setting keeps the PC from sleeping while an agent works. It is off by default.

## 4. Solution layout

Mirrors Kabelpost:

```
Agentur.slnx
Directory.Build.props        hybrid CRT
build.ps1                    Debug/Release, x64/ARM64, -Installer, -Zip, -Store, runs tests
src/
  Agentur.Core/              no window, no processes; fully unit-tested
    Agents/                  the base of a conversation (Session), and each agent and what is different about it (Agent)
    Agents/Claude/           stream-json reader and writer, transcript reader
    Agents/Acp/              JSON-RPC and ACP, used by Copilot and OpenCode
    Projects/                folders, worktree naming, conversation discovery
    Git/                     reads what git prints: status, counts, commits
    Tasks/                   reads a project's task files (Backlog.md)
    Todo/                    the to-do list of all projects, and the tools agents keep it with
    Others/                  who else works in a folder, and the tools agents learn it and send with
    Store/                   schema, migrations, queries, FTS
    Render/                  Markdown, diffs, the chat page
    Ui/                      MainModel: what the window shows, and why
    Settings, Json, DateTime, FlyoutPlacement
  agentur-todo/              a small exe that agents reach the to-do list through, and with --others each other
  Agentur/                   the exe
    Host/, Ui/, Panel/       one folder per role
    Native/                  child processes, finding the CLIs, git, credentials, toasts
    Strings/, Controls/, Assets/
third_party/                 sqlite, md4c, highlight.js, xterm.js, fluent-icons, and the licence of primer's colours
tests/
  Agentur.Tests/
  transcripts/               recorded agent output, anonymised
  fake-agent/                a small exe that plays a recording back over stdio
packaging/store, installer/Agentur.iss
site/                        website and privacy page
```

Taken from Kabelpost with new names: `Link`, `Json`, `Settings`,
`FlyoutPlacement`, the panel's window and its accessibility tree, `Credentials`,
`Toasts`, `Shell`, `Crash`, the strings table and its script, `build.ps1` and
the packaging. They are copied, not shared as a library, as Kabelpost did with
Astro Dimmer.

Core reaches agents through a small `Pipe` interface (read line, write line,
close). Tests use an in-memory script, so both protocols are tested without a
CLI, an account or a network.

## 5. Projects, conversations and agents

| Concept | What it is | Example |
| --- | --- | --- |
| **Agent** | A command-line tool Agentur can run | Claude Agent, GitHub Copilot, OpenCode |
| **Project** | A folder on the PC | `C:\Dev\Kabelpost` |
| **Conversation** | One session with one agent in one project | "Fix the tray badge" |

**All projects** is for what concerns several projects, or how the user works with agents in general, such as what uses their
plan's limits. It is a project like the others, always there, with an empty folder of Agentur's own:
`%USERPROFILE%\.agentur\all-projects`. That folder is trusted by itself, and only it.

- An agent there may read in the folders of the projects on the left without asking (`--add-dir`), if the user has trusted them. Changes are asked for as in any conversation.
- It is told which projects there are, that their own instructions are not read for it, and to put nothing in the empty folder: Claude Code with
  `--append-system-prompt`, Copilot CLI with a file (`COPILOT_CUSTOM_INSTRUCTIONS_DIRS`). It learns of a new project the next time it starts.
- It has no tasks, to-do list, changes or favorite, and cannot be removed. Beside the others in a list of what they use, it is called "Conversations for all projects", not to be taken for their sum.

A conversation keeps its agent for life. **Continue with another agent** starts a
new conversation in the same project with the old one's text as its first
message, for the user to edit and send. It is in the conversation's menu when the other agent is
installed. The text is what the user wrote, the last answer of each turn and the names of the changed files, not
what the tools wrote: that is long, costs tokens, and the files are still in the folder. It is at most about 12,000
characters: the first message, and then as much of the end as there is room for.

**States**

| State | Meaning | Shown as |
| --- | --- | --- |
| Working | A turn is running | Subdued green arc that turns, and **Working** at the end of the chat |
| Waiting for you | A permission request or question is open | Orange disc with an exclamation mark, and a bold title |
| Queued | Waiting for a free place (§3) | Grey clock |
| Background | No turn is running, but a background task is or a wakeup is scheduled (§3) | Green ring with a dot in it; "Running in the background" or "Will continue at 14:00" |
| Done | Finished since the user last looked | Blue dot and a bold title |
| Idle | Finished and seen | Nothing |
| Failed | The agent stopped with an error | Red disc with a cross |

Needs you, Working, Queued and Failed go before Background. A conversation with background work that also has
an unread answer has its title in bold.

**Several in one folder.** Conversations may work in the same folder at the same time, on the same files. Agentur does not keep them
apart; it tells each agent about the others, so that they keep out of each other's way. A worktree (§11) is still there for
work that should be apart.

- **Who works where.** The host writes `others.json` in its own folder whenever it changes, and what each has changed at most
  every two seconds: the conversations that work, wait for the user, are queued or have work in the background, with title, agent,
  folder and the files that their edit tools have changed since the process started. One open in another program is not among them.
- **The tools.** `agentur-todo.exe --others` is a second MCP server, `agentur-others`, given to every agent with the to-do list and
  allowed without asking. `list` names the others in the same folder (as Windows compares folders) and their files. `send` leaves a
  message for one of them in `messages\` in Agentur's folder. The host looks there every second while an agent runs.
  `terminals`, `terminal_output`, `run_in_terminal` and `stop_terminal` use the project's terminals (§8); all but
  `run_in_terminal`, which runs a command and is asked, are allowed without asking.
- **What they are told.** The server's instructions name who was at work when the agent started, and ask it to call `list` at the
  start of a task that changes files and before it commits, stashes, resets or builds. It is to commit only the files it changed, by name, also
  when it is alone, since the rest may be the user's, and never with `git add -A`, `commit -a`, `stash`, `reset --hard` or
  `clean` unless the user asks. It is to leave what another has changed alone, or ask it first. Copilot gets the same as
  `others.instructions.md` in `agent-rules`.
- **When another begins.** An agent at work is told once, while it runs, of each conversation that begins a turn in its
  folder, as a message given to the running turn (*Send now*). One that starts later reads who is there in the instructions.
- **A message** is passed on only between two that were at work in the same folder when it was sent; if the turn of the other has ended since, it begins a new one. It goes into the running turn, or waits for
  the next one, and says whom it is from and that it is from another agent, not the user. It shows in the chat as what was sent.
- There is no bar that suggests a worktree: agents that know of each other could share the folder without one.

**What the agents read.** A project's **Settings** tab begins with three sections, in the manner of a claude.ai Project's
knowledge and instructions, but with the folder as the knowledge. "All projects" has none of them: it has its own (above).

- **Instructions the agents read** lists the instruction files that are there, and which agents read them, as their makers'
  documentation names them (`Instructions.h`): in the folder `CLAUDE.md`, `.claude\CLAUDE.md`, `CLAUDE.local.md`,
  `.claude\rules\*.md`, `AGENTS.md`, `.github\copilot-instructions.md`, `.github\instructions\**\*.instructions.md` and
  `GEMINI.md`; and the user's own `CLAUDE.md` (in `CLAUDE_CONFIG_DIR` if set), `.copilot\copilot-instructions.md` and
  `.config\opencode\AGENTS.md`, marked as read in every project. OpenCode reads a `CLAUDE.md` only where there is no
  `AGENTS.md`. Folders above the project and files that one takes in are not looked for. A file opens in the viewer (§8); Agentur
  does not change them, an agent does.
- **Your own instructions** are text the user gives Agentur for the project, at most 8,000 characters, since they go on the
  command line. They are kept in the store, never in the folder, so they are not committed, and work in every worktree of the
  project. Claude Code gets them with `--append-system-prompt`, Copilot CLI as `project.instructions.md` in a folder of its own for
  the project (`project-rules\<id>`), named in `COPILOT_CUSTOM_INSTRUCTIONS_DIRS` beside `agent-rules`. They are said to be the
  user's, given to Agentur, and not to be written into any file. OpenCode does not get them.
- **Folders the agents may also read**: specifications, designs or a library kept elsewhere, at most 20. They go with `--add-dir`
  to Claude Code and Copilot CLI, which may then read there without asking; changes are asked for as in the project. A folder
  that is not there is shown as not found and left out until it is. Adding one is trusting it: there is no question as for a
  project. OpenCode does not get them.
- A change is saved at once and reaches an agent when its process next starts; one that is running keeps what it had. A
  conversation started in a terminal or another editor gets none of it.

**Finding existing conversations.** The host looks at startup, when the window
opens, and when the folders change.

- **Claude:** `%USERPROFILE%\.claude\projects\<folder>\*.jsonl`, or under
  `CLAUDE_CONFIG_DIR`. Only the first and last 64 KB of each file are read, for
  the working folder, title and time. A transcript can be over 1 GB, so no file is
  read whole to build the list. Opening a conversation reads backwards from the
  end, and more as the user scrolls up.
- **Copilot** is asked, over ACP. When the window opens or a conversation is shown, but at most once a
  minute, a process of it lists what it has (`session/list`) and ends. Looking at one that is not here,
  or that has changed since, starts a process that loads it (`session/load`), which tells all of it. That
  goes in the store, with only what is new added. The process is ended when another conversation is shown.
  No message is sent for this. The text of one that has never been looked at cannot be searched for, only
  its title.
- Neither transcript format is documented as stable. The reader skips records it
  does not know. If a file cannot be understood, the conversation is still
  listed, with its folder and time, and can still be resumed.
- Agentur **never writes to, moves or deletes** the tools' own files. Removing a
  conversation, by hiding or deleting it, does so in Agentur only, and the dialog for deleting says so.
- **Deleting a conversation** ends its agent and takes its messages, drafts, permission history and search text out of the store. Its
  id and the agent's own id for it stay in `deleted`, so that it is not found in the agent's files and listed again.

**The same conversation in two places.** Claude Code keeps a file for each of its running
processes in `.claude\sessions`, with the conversation it has open. If one of those is not
Agentur's own, the conversation is open in a terminal or another editor.
It is then shown read-only, following along, with **Continue in a copy** (Claude:
`--fork-session`). The copy is named "Fix the tray badge (copy)". Only the `.json` files there are
read, never the key files beside them. If Claude Code stops writing them, Agentur no longer
notices; that a transcript grows is not used as a sign.

Copilot marks a conversation with a file named after the process
(`.copilot\session-state\<id>\inuse.<process>.lock`), but only while a turn runs or a terminal has it
open, not while another program has merely loaded it. Agentur reads only the name. One that is marked is read-only
until it is closed there, and is then loaded again. It cannot be followed while it is open, nor copied:
Copilot has no way to do either. When its `events.jsonl` was last written tells that something was said
elsewhere in between; the file is not read.

Projects appear when they have a conversation from the last 30 days, or when the
user adds the folder. Older ones are under "More projects". A folder that no
longer exists is shown greyed, and its conversations can be read but not resumed.

## 6. Talking to the agents

### One set of events

Both protocols are turned into the same events, which are all that the store,
the window and the panel ever see.

| Event | Claude Code | ACP (Copilot) |
| --- | --- | --- |
| Session started | `system` / `init` | result of `session/new` |
| MCP servers without connection | `mcp_servers` in `init`: `failed` or `needs-auth`; when one was `pending`, the `mcp_status` control request after the turn | not told |
| Text, a piece at a time | `stream_event` with a text delta | `agent_message_chunk` |
| Thinking | thinking deltas | `agent_thought_chunk` |
| Tool started, changed, finished | `tool_use` and `tool_result` blocks | `tool_call`, `tool_call_update` |
| File change | edit tools' input | tool content of type `diff` |
| Task list | `TodoWrite`, `TaskCreate`, `TaskUpdate` | `plan` |
| Plan to approve | `ExitPlanMode` | none: the plan is ordinary text, and the mode is changed by the user |
| Permission request | permission prompt | `session/request_permission` |
| Question with choices | `AskUserQuestion` | `elicitation/create`, as a form |
| Form or link from an MCP server | `elicitation` control request | `elicitation/create` |
| Background task | `task_started`, `task_progress` and `task_summary` (both the progress on the call's line), `task_updated`, `task_notification`; `background_tasks_changed` lists those running | a shell call that goes on; how it ended is in a note in a later answer |
| Turn the agent started itself | `init` without a user message; `origin` in its `result` says why | words that come when no message was sent |
| Turn ended | `result` | `stopReason` of `session/prompt` |
| Usage and cost | in `result` | `usage_update`, if sent |
| Context: how much is used, and how much there is room for | `usage` as below; `contextWindow` under `modelUsage` in `result` | `usage_update`, if sent |
| Prompt cache: size, lifetime, last used | `usage` in the main conversation's `assistant` messages | not told: no cache line for Copilot |

An event Agentur does not know is kept in the store as it came and shown as a
collapsed "Other activity" line. It is never dropped silently, and never ends the
conversation.

**Capabilities.** Each agent reports what it can do: resume, fork, change model,
change effort, change mode, take images, list sessions, be reached remotely, report its
context and prompt cache. In the code they are what `Agents::Session` returns nothing for, and a few fields of
`Agents::Agent`.
The UI hides what is missing. No code outside `Agents/` asks which agent it is talking to.

### Claude

Started in the project's folder as:

```
claude -p --input-format stream-json --output-format stream-json --verbose
       --include-partial-messages --permission-prompt-tool stdio
       --permission-mode <mode> [--model <model>] [--effort <level>]
       [--resume <id> | --session-id <uuid>] [--chrome]
```

- One sent while a turn runs is read after the step it is at, or has a turn of its own when it came too late. It is
  sent with a `uuid`, and `command_lifecycle` with `started` says that it is read. `interrupt` does not stop one that is not read:
  `cancel_async_message` takes it back.
- The process stays up between turns, and each message is one line on stdin.
- Models and slash commands come from the answer to the `initialize` request, so
  Agentur keeps no list of its own.
- The same answer says for each model whether it takes an effort level and which
  (`supportsEffort`, `supportedEffortLevels`). `--effort` sets it at the start. In a running process
  it is changed with `apply_flag_settings` (`effortLevel`; null is the model's own), and
  `get_settings` says which level is in use. If that stops working, Agentur ends the process between
  turns and resumes the conversation with the new level.
- A model or effort chosen during a turn is sent when the turn ends. One chosen while the process
  starts is sent before the first message.
- The process gets `CLAUDE_CODE_ENABLE_TODO_TOOLS=1` in its environment. Without it, version 2.1.337
  leaves out the task list when it is not run in a terminal.
- `--chrome` is given when the user has turned Claude in Chrome on for all conversations (`/chrome` in a
  terminal, `claudeInChromeDefaultEnabled` in `.claude.json`, in `CLAUDE_CONFIG_DIR` or the user's folder).
  Started with `-p`, version 2.1.337 leaves it off without the flag. Nothing else in that file is read.
- What a background task has written is asked for with `get_task_output`, every two seconds while the
  conversation is on show and once more when the task ends.
- `--permission-mode` is always given. Without it Claude Code takes the mode from the user's own
  settings, which can be `bypassPermissions`. `manual` is reported back as `default`.
- Stopping a turn sends an interrupt request. Claude Code 2.1.337 then reports the turn as
  `error_during_execution` and exits with code 1. After a stop, that is not a failure. If the turn has not ended after
  five seconds, the process is ended and the conversation resumed on the next
  message.
- **What is documented and what is not.** The flags and output messages are in
  Claude Code's documentation. The `control_request` / `control_response` messages
  are not, but Anthropic's Agent SDK publishes type definitions for them
  (`sdk.d.ts`; 0.3.358 was read for this document). Agentur follows those, without
  shipping the SDK. They carry no promise to stay the same, so all of it is kept in
  one file, `Claude/Control.cpp`.
- Changing the model makes Claude Code send a user message in a `<local-command-stdout>` tag. It is
  hidden, like other text in tags (§8).
- **Fallback for permissions:** the documented form
  `--permission-prompt-tool mcp__<server>__<tool>`, where Agentur supplies the
  MCP tool. It is built only if the control messages prove unreliable.

### Copilot

Started as `copilot --acp --stdio` in the project's folder.

Recorded from Copilot CLI 1.0.129.

- `initialize`, then `session/new` or `session/load`. Messages go in `session/prompt`, and
  `session/cancel` stops.
- **Settings** come as `configOptions`: mode (Agent, Plan, Autopilot), model, sometimes effort, and `allow_all`.
  A process begins as the user's own settings say, which can be to allow everything, so Agentur
  sets all of them before the first message is sent, as it does for Claude (`--permission-mode`).
- **Permissions:** what "always" covers was tested, and the button says it: all commands with the same program,
  all edits, or one MCP tool, in this conversation and also after a restart. A kind that has not been tested is not
  offered. Denying ends the turn, so what the user writes with a denial is sent as the next message.
- **Questions and forms:** Agentur says that it can show forms and links (`clientCapabilities.elicitation`), and
  Copilot's own questions come that way. On the way Copilot leaves out which fields are required and their
  limits. Agentur takes both from the call the question was made with.
- Agentur does **not** offer ACP's file system and terminal capabilities. The
  protocol then forbids the agent to ask for them, and Copilot uses its own tools
  under its own rules.
- `COPILOT_AUTO_UPDATE=false` is given, so that a conversation is not held up by an update.
- What Copilot itself says in between, such as `Info:` and `Error:` lines and notes about its shells, is
  told from the model's words by having no `messageId`, and becomes notices.
- **Not known:** what it answers when nobody is signed in. Agentur looks for the likely words, and shows how to
  sign in.

### OpenCode

Started as `opencode acp` in the project's folder, through the same ACP code as Copilot (`Agents/Acp/`), with
what is its own in `Agents/Acp/OpenCode.cpp`. Recorded from OpenCode 2.7.0 with its free model
(`tests/transcripts/opencode`).

- It asks before nothing unless it is told to. Agentur tells it in its settings, which it reads from
  `OPENCODE_CONFIG_CONTENT` (so nothing is written into the project): `edit` and `bash` are `ask`, or `allow` when
  the conversation starts in Bypass. `OPENCODE_DISABLE_AUTOUPDATE` is set as for Copilot.
- Agentur's MCP servers (to-do list, others in the folder) go in the same settings, under `mcp`. It calls them through
  a code tool of its own (`tools["agentur-todo"].list()`), shown as **Execute** with its code and answer. It follows
  what the servers say of themselves, so it needs no rule files.
- **Settings** come as `configOptions`: model (`opencode/big-pickle` and others, named with whose they are) and mode,
  where its usual mode is called `build` (Copilot: `agent`) and `plan` reads only. It has no Bypass of its own.
- **Permissions:** its first request has the id 0. The choices are `once`, `always` and `reject`. "Always" for edits
  is all edits in this conversation; for a command it is not offered, since what it covers was not tested. Refusing
  ends the turn as `cancelled`, which Agentur does not show as stopped.
- Its tools: `read` (the lines come numbered, which Agentur takes off), `glob`, `grep`, `edit` (`oldString`), `write`,
  `shell` (its exit code in `rawOutput.metadata.exit`), `todowrite`, `task`. Paths are from the folder; Agentur shows
  the full one from `locations`.
- Its conversations are in a database of its own, so it is asked for them (`session/list`, without a folder: all of
  them). Whether one is open elsewhere, and when it last changed, is not known (`Open` and `Changed` are empty).
- Its token use and plan are counted and shown as Claude's (§8, **Token use** and **Plan usage**).
- **Not yet:** the conversation about all projects (§5) does not tell it of the projects.

### Remote Control

[Remote Control](https://code.claude.com/docs/en/remote-control) lets the user follow
and steer a conversation running on this PC from the Claude app or claude.ai/code.
Agentur uses Claude Code's own and adds no server, protocol or phone app.

- **Available on your phone** is a switch in a Claude conversation's **…** menu, off by
  default. Typing `/rc` or `/remote-control` does the same, as in Anthropic's VS Code
  extension. While on, the left side shows a **Remote** label (§8), and the menu
  has **Open in browser** and **Copy link**. The bar under the message box has a
  **Remote** tag in the accent color right after the model; it opens the same two and a
  way to turn it off.
- **Turning it on** is a control request to the running process,
  `{"subtype": "remote_control", "enabled": true, "name": "<title>"}`, so nothing
  restarts. Whether it can be sent in the middle of a turn is tested in M0. This is what
  the VS Code extension does, and it runs Claude Code in the same JSON mode as Agentur
  (seen in extension 2.1.358). The `initialize` answer says whether Remote Control is available
  (`remote_control_available`).
- **`/rc` is Agentur's to handle.** In JSON mode Claude Code does not list it among its
  commands, so Agentur adds it to the `/` list and sends the request itself.
- **If the request stops working.** It is not in the Agent SDK's published types, so it may
  change without notice. The second way is to start the process with the setting
  `remoteControlAtStartup`, through `--settings`, and resume the conversation. That is
  untested.
- **Last resort: Move to a terminal.** Agentur ends its own process and opens
  `claude --resume <id> --remote-control` in a terminal. The conversation is then followed
  read-only in Agentur, like any other open elsewhere (§5), until the terminal is closed.
- **Messages from the phone** appear in the chat as the user's own.
- **Requests** can be answered in either place, and the first answer counts. When it came
  from the phone, Claude Code withdraws the request (`control_cancel_request`). The chat,
  the panel and the notification then close theirs at once, and `permission_log` says
  "answered on another device". An answer in Agentur that came too late is not shown as
  given.
- **Mode and model** can be changed from the phone too. Agentur always shows what Claude
  Code reports, not what was last chosen in Agentur.
- **If the user has turned it on for all sessions** in Claude Code, Agentur shows it as on.
  It never hides that a conversation can be reached.
- **When it is not offered.** It needs a paid Claude plan. It does not work with an API key,
  and a Team or Enterprise owner must have allowed it. The switch is then greyed, with the
  reason.
- **Sleep.** The phone loses contact when the PC sleeps. Turning the switch on offers the
  setting that keeps the PC awake while an agent works (§3), and says that an idle
  conversation is out of reach while the PC sleeps.
- **What the user is told** the first time: the conversation is stored on Anthropic's servers
  while connected, and anyone signed in to their Claude account can send messages and allow
  commands on this PC.

The Agent SDK also has a lower-level interface for hosting Remote Control (`/bridge`, marked
alpha). Agentur does not use it: it would mean handling session credentials, which §12 rules
out.

GitHub Copilot does not get the switch in v1. Whether Copilot CLI has something similar has
not been checked.

### Versions

Each agent has a lowest supported version, checked with `--version`. A newer,
untested version is allowed. If its handshake fails, the conversation shows what
was received, a link to update Agentur, and **Open in terminal**, which resumes
the same conversation in the CLI itself.

## 7. Local store and search

One SQLite database at `%LOCALAPPDATA%\Agentur\agentur.db` (the package's
`LocalState` when installed from the Store), in WAL mode.

Main tables: `project`, `conversation` (agent, the agent's session id, title,
state, model, effort, mode, worktree, times), `item` (a message, tool call, change or
request, in order), `worktree` (folder, project, branch, starting commit, whether the branch is Agentur's own), `attachment`, `permission_log`, `draft`, `terminal` (a project's terminals with what they wrote, §8), `choices` (the models and modes an agent last said it has, so that they can be chosen before it runs) and `fts_item`.

- Conversations run in Agentur are stored as they happen.
- Conversations found elsewhere are listed at once, and their text is indexed in
  the background at low priority, newest first, with a limit of 20 MB of text per
  conversation. Tool output is not indexed. Meanwhile, who is at work is looked at once a second at most, or
  when Claude Code says so, not between any two files.
- What the user waits for goes before what other programs do: the host's main thread and the one that reads
  a conversation's history have higher priority than normal. A Debug build reads a page of history about six times
  slower than a Release build, so Agentur is used as a Release build.
- An old conversation gone on with in Agentur is not copied: its earlier part is still read from
  the tool's own file, up to where Agentur took over.
- Tool output over 256 KB is cut in the store, with a line saying how much is
  missing. Data (JSON) that is cut is left out whole, since half of it could only be shown as signs. Changes to files
  are not output, and are never cut. This is only what Agentur shows: the agent has its own history.
- Unsent text is kept per conversation, so switching or closing loses nothing.

**The search box** takes plain words plus `project:`, `agent:`, `is:waiting`,
`is:working`, `file:`, `before:` and `after:`. Results are grouped by project and
open at the matching message.

## 8. User interface

Windows Settings is the model, as in Kabelpost: `NavigationView` in Left mode,
Mica, and the same type ramp and spacing. What the window shows lives in
`Agentur.Core/Ui/MainModel`, tested without a window.

```
┌──────────────────────────────────────────────────────────────────────────┐
│ ◈ Agentur           [ 🔍 Search all conversations         ]       — □ ✕  │
├───────────────────────┬──────────────────────────────────────────────────┤
│ ▾ Kabelpost         ＋ │  Fix the tray badge            Changes 3  ◫  …   │
│   ● Update the listing│  Kabelpost · Claude Agent                        │
│                   now │ ──────────────────────────────────────────────── │
│   ● Fix the tray badge│                  The badge stays after the panel │
│                   now │                  has been opened. Can you look?  │
│   Calendar colours    │                                                  │
│          [Copilot] 5h │  The panel clears it, but the host sets it again │
│ ▾ Shapeword         ＋ │  on the next sync.                               │
│   Faster previews  1d │   ▸ Read Host.cpp, PanelWindow.cpp               │
│ ▸ More projects       │   ▾ Edited Host.cpp                      +4 −1   │
│                       │       - badge.Set(true);                         │
│                       │       + if (newest > lastSeen) badge.Set(true);  │
│                       │   ● Working…                                     │
│                       │ ┌──────────────────────────────────────────────┐ │
│ ⊕ Add project         │ │ Write a message                              │ │
│ ⚙ Settings            │ │ ＋                      Opus 5.5 · High ▾  ◔ ➤ │ │
└───────────────────────┴──────────────────────────────────────────────────┘
```

**Icons** are coloured, unlike Kabelpost's: Microsoft's Fluent UI System Icons (MIT), on the left
side and in the search box. The chat's activity lines have dots instead (below). In the message box, its menus and lists they are
plain, in the text's colour. Small signs that only control the window
stay plain: chevrons, the pane and window buttons and the pin. So does the tray icon, which follows the
taskbar's own symbols: the logo's two bubbles and three dots ([brand/mark.svg](brand/mark.svg)) as an outline, white or
black to suit the taskbar, drawn in code by `TrayIcon.cpp` ([brand/tray.svg](brand/tray.svg) is the same drawing).
It is Agentur's own drawing, not the Segoe glyph it resembles. Conversations on the left side have a sign of their state instead (below).

**Left side**

- Projects, each with its conversations and terminals (below) together, the ones needing the user first and
  then by latest activity. A closed project shows the sign that matters most among its conversations, and how many need the user when
  they are several.
- A project in git shows how many files are changed and not committed, such as **3 files**. With
  none, but commits to push or pull as of the last fetch, it shows **Sync 2↑ 1↓** there: a click opens Changes and starts
  Sync (§11). It says **Syncing** meanwhile. With neither, nothing is shown. A click on the files opens them beside the chat (§11).
- A conversation has one line: its title, and at the end how long ago it was used ("now", "15h",
  "1d"). Before the title is the sign of its state (section 5), when there is something to tell. Each has a shape
  of its own and not only a colour, for those who do not see the difference. The signs stand under the projects'
  folders and keep their room when there is none, so the titles are in line. The tooltip and Narrator say
  it in words, with what the agent is doing ("Editing Host.cpp").
- Small labels before the time tell what differs from the usual, so most rows
  have none: **Worktree** (§11) and **Remote** while Remote Control is on (§6). Each comes with its feature, so M2 has the
  place for them but nothing to put there. With too little room the text is cut
  before the labels are. Narrator reads the title, the state and then the labels.
- Which agent a conversation has (**Copilot** or **Claude**) is not on the row, where the title needs the room. When the
  project's conversations use both, the tooltip ends with it and Narrator says it after the state.
- A project keeps to one line. Its row is the one marked while its page is on show.
- The five latest conversations show under each project, the rest under "More".
- Right-click a conversation: rename, pin, pin to the board, open in terminal, hide older, hide. "Hide older" hides those of
  its project used before it, also those under "More", but not those pinned, nor those that work or need the user.
- Pointing at a conversation shows a cross in the place of its age. It hides the conversation at once, without a question, since the
  project's page has it and can show it again. An agent at work in it goes on. When it is the one on show, hidden or deleted, the chat
  goes to the conversation below it on the left, or above it; to a new conversation only when there is no other.
  Right-click a project: new conversation, open folder, open in editor, add to or remove from the favorites, move a favorite up or down, remove from Agentur (the folder stays, and it comes back when it is added). In a git
  project also a new conversation in a worktree, and its changes (§11).
- **Order.** Projects stand by name, as the user's Windows region sorts: å, ä and ö are last in Swedish, and 2 is before 10.
- **All projects** (§5) is with Token use and Tasks above the list, and stays there when the list scrolls. A press opens its latest conversation, or a
  new one when there is none; pressed again, the page with all of its conversations. It shows their sign as a closed project does.
- **Unread** is first in the list, over a line, when there is something in it: every conversation, whichever project it is in, that has an answer not yet
  seen or waits for the user. Those that wait are first, then the latest. The project's name is under the title. They are in their projects too, so
  that nothing changes place there. One that is opened from here stays until another is on show, so that it is not gone from under the pointer. Pointing
  at one shows a tick in the place of its age, which marks it as read; what waits for an answer has none. More than five are behind "more", but never one that waits.
- **Favorites.** A project dragged to the top is a favorite: it stands above a line, and no longer among the others. The favorites are in the order
  the user drags them to; a line shows where one will land. Dragged below the line it is no favorite any longer, and stands by its name again. Without
  any, a row at the top says where to drop while a project is dragged. With the list scrolled down, dropping above the list does the same.
- **+** at the right of a project starts a conversation in it. **Add project**, at the bottom above
  Settings, asks for a folder and starts one there. An added project stays although it is empty, and has
  the conversations that were already in that folder. Nothing else is listed: a folder that only Claude Code or
  Copilot CLI has been used in is kept in the store as hidden, and not searched. The list is in
  `agentur.db` in the user's own local folder (§7).

**Left side collapsed**

The button in the title bar collapses the left side to a row of icons, and the window
becomes one calm chat. It is remembered. A window too narrow for both is collapsed too, and
the button then opens the left side over the chat for a moment.

- Every row of the open left side is an icon, at the same height, and does the same when clicked. Its name is a tip.
  A project's tip is its path; a conversation's has no path, since it stands under its project.
- A conversation is the same sign as when open, at the same place; one with nothing to tell is a faint dot.
- A project's folder has a badge with the first letter of its name. A closed project has the sign that matters most among its
  conversations in place of the folder, with the letter still there.
- **New conversation** is at the bottom, above **Add project** and **Settings**, since the projects' own buttons for it have no room.
- The search box goes. The title bar has the title instead, and "· Needs you"
  when it does.
- The window can be moved by all of the title bar that is not a button or the search box. The window tells Windows itself where those are, each time
  something in the bar has moved: WinUI's own control does so only when the bar changes size, and with the places from before.
- The chat and the message box are narrower, 680 px, and centred.

**Chats**

- The window opens on the conversation last looked at, with what was written but not sent, and
  otherwise on an empty chat, ready to write in. There is no welcome page. Only while no agent is on the PC does the page to choose one
  stand in place of the greeting and the message box (§12).
- A new conversation the user asks for (Ctrl+N, **+** on a project or All projects, **New conversation** in a menu) begins with an empty message box:
  what was written in the empty chat before and not sent goes, attached files too. It stays while they only go to other conversations and back, and when the
  window is closed and opened again. What Agentur puts in the box for them (a task, a fix for the plan, what another agent is to go on with) is put there
  after it is emptied; when they close the window, it goes unless they have changed it.
- An empty chat has a greeting and the message box in the middle of the window. When the
  first message is sent, the greeting goes and the box moves to the bottom. This is so with
  the left side open as well.
- What is new fades in over a quarter of a second. "Working…" with a green
  dot is the last line of the conversation for as long as the agent works. That it starts or waits in the queue is said there too.
- Every step has a dot in the margin that says how it went: green when done, red when it failed or was refused, and one that pulses
  while the agent is at it. What is said and thought has a gray one. The dots stay. The lines have no icons: the words say what was done.
  Several steps in one line pulse until the last is done, and are red when any failed; the line says how many.
- **What to say next.** After a turn Claude Code may suggest the next message (`promptSuggestions` in `initialize`, then `prompt_suggestion`). It
  stands in the empty message box, in gray italics. Tab or the right arrow writes it there, to be changed or sent; it is never sent by
  itself. It goes when something else is written or the agent begins again. Claude Code makes it with a short request to the
  same model, which counts toward the plan, and makes none after the first message, in plan mode or near the limit.
  Agentur starts it with `CLAUDE_CODE_ENABLE_PROMPT_SUGGESTION=1`: without it, version 2.1.337 outside a terminal suggests only
  while a switch on Anthropic's side allows it, and after eight turns without seeing anyone at its own keyboard (under Agentur
  it never does) only at turns 16, 32, 64 and so on. With it, there is a suggestion after every turn the rules above allow.
- The arrow at the left of the title bar goes back the way the user came, as in a browser: from a conversation to the
  project page, permission history or conversation it was opened from, and from Settings to the chats as they were left.
  A project page comes back with the same tab. What has been removed meanwhile is passed over, and the arrow is grey when there is nothing to go back to.
  It remembers the last 50 steps, until the window is closed.
- There is nothing above the conversation: its name is on the left. Only with some pinned to the board has each a thin line
  with its name, and those pinned a button that takes them off.
- While an answer is written, the page glides after it instead of jumping a line at a time,
  with some space left under the text. Scrolling up stops it at once. Sending a message goes
  to the end. With animations turned off in Windows, nothing fades or glides.
- **The board.** A conversation dragged from the left into the chats is pinned there, as **Pin to the board** in its menu and
  Ctrl+click do. Up to three are pinned. One chat is never pinned: it shows what is chosen on the left, and new conversations.
  Choosing one that is pinned goes to it. If the one in that chat is pinned, that chat is empty.
- While dragging, a frame shows where it will land. Every place of the board as it will be takes it, also that of the chat that
  shows what is chosen on the left: the dragged one is pinned there, and that chat goes beside it. Where that chat stands is kept,
  also after a restart; without a place given (the menu, Ctrl+click) one is pinned before it when it is last, else after the others.
  On a full board it takes the place of the one it is dropped on, or is shown in that chat. One that is pinned already moves.
  After a drop, the chat that was in use stays in use, and so does what is chosen on the left; the dragged one is not chosen.
  Ctrl+1 to 4 and the tabs go by the order on the board.
- The chats stand side by side, then two by two. Each needs 420 px. When the window is too narrow, the active
  chat is shown and the others wait as tabs.
- **The lines between the parts can be dragged:** the left side's edge, Changes' edge, and those between chats side by side
  or two by two. The pointer shows arrows there, and an accent bar while it is dragged. Each line can also be reached with
  Tab and moved with the arrow keys (16 px, with Ctrl 64), and a double-click or Enter puts it back. The left side and
  Changes keep their width (`navPaneWidth`, at text size 100 %, and `changesWidth`; 0 is 42 % of the room). A chat keeps
  300 px beside another and 200 px below one, and the shares are even again when chats come or go. Splitter.cpp,
  MainWindow.Splitters.cpp.
- There is one board, for all projects. It is there again when the window is opened.
- One waiting for its turn stands above the message box, where it can be changed or taken back, and is sent
  when the turn ends. When several wait, they are sent together as one message, in order, with an empty line between
  them and all their files, so that the agent reads them in one turn. After **Stop**, a failure or a restart they are
  kept there until the user sends them. Each is one line; a click on it shows all of it, with its line breaks, its
  pictures and the name of every other file, and another click makes it one line again.
- Text appears as it is written. The view follows the end only while the user is
  at the end. Anywhere else a **Latest messages** button at the bottom goes there. It takes the accent colour and says **New messages** when
  something has been written meanwhile.
- Code in an answer has a button to copy it. A wide table scrolls sideways, line breaks are kept, and what the user opens stays where it is while the agent goes on writing.
- **Names of files** in an answer, such as `src/a.cpp:12`, are links when the file is there: in the conversation's folder, or
  the only one of that name that the agent has read or changed. Another computer is never asked. What was not there
  is looked for again when the turn is over.
- **Try again** stands under an error that a conversation has ended with: a failed turn, a limit or a program that
  stopped. It sends those words as the user's message, as the agent has what was said before.
- While an answer is being written, bold, code and links that are still open are shown as if closed, and a table waits for
  its second line, so that Markdown's marks do not flash by.
- **The agent's task list** is one line in each turn that has one, where the agent made it: "Task list: 3 of 6 done · Running the tests". It is updated there, opens to the
  tasks, and scrolls with the rest. The list as it is now also stands on the message box, as long as some of it is left to do
  (below).
- Tool calls are one line each and open on a click. Several commands, reads or searches in
  a row share one line that sums them up (**Summary line** below). A failed one says so without
  being opened. A failed command shows the end of what it printed (**Commands** below).
- Changes are shown as code in the colours of its language, with line numbers and the words that differ within a line marked.
  In the conversation there is the beginning of it. A click opens the whole over the page, in one column with
  **+** and **−** before what is added and removed. Escape closes it. The Git view has whole changes under each file.
  A click on a file name opens it over the page, as the Git view does: all of it, with what is not committed marked
  when git has it among the changes, and the line it names marked and in view. A picture is shown, and a drawing
  (SVG) above its text. A PDF of up to 32 MB is shown in WebView2's own viewer, with its pages, search and zoom, but
  no saving or printing; that viewer reads it in the browser's sandbox, and the page lets in no other frame than one
  it made itself (`frame-src blob:`). Of a long file the beginning is shown, and what is neither text, a picture nor
  a PDF says that it cannot be shown. **A click in Agentur never opens a file in another program**: **Open in the editor** at the top
  of the viewer does, at that line: VS Code if installed, otherwise the default app, or one chosen in Settings.
  The same goes for file links in the Git view, a task's number and the third-party notices.
- **Changes** (Ctrl+Shift+G) in a conversation's or project's menu opens the Git view beside the chat (§11), as does
  the number of changed files on the left.
- Work done by a sub-agent is folded under the call that started it. What it asks the user is shown also while it is folded.
  One in the background may ask after the turn is over: then its request stands last in the conversation, says which
  sub-agent asks, and stays until it is answered.
  Its steps are not in the conversation's file: Claude Code writes them in `subagents\agent-<id>.jsonl` beside it, with a
  `.meta.json` that names the call. They are read when its line is opened.
- Output that was too long for the agent shows its beginning, and a link opens the file with all of it.
- Only the latest 100 items are drawn. Scrolling up loads more.

**Cards**

Some of what an agent sends is not text but something to answer or follow. Each kind has a
card of its own in the chat:

| Card | What the user can do |
| --- | --- |
| **Permission** | See the whole request, then allow, always allow or deny (§10) |
| **Question** | Choose among options, or answer in their own words |
| **Plan** | Read the plan, then approve it or ask for changes |
| **Form** | Fill in fields an MCP server asks for, or agree to open a link |
| **Background task** | Follow a command or sub-agent still running, and stop it |

```
┌──────────────────────────────────────────────────────────┐
│ Claude Agent asks                      Storage · Format  │
│ Where should the drafts be kept?                         │
│  (•) In the database            One file to back up      │
│  ( ) As files in a folder       Can be read elsewhere    │
│  ( ) Other: [                                         ]  │
│                                                  [Send]  │
└──────────────────────────────────────────────────────────┘
```

- **Question.** Claude asks one to four questions at a time, each with two to four options
  and a short heading. Several questions are steps in one card, named by their headings. Options
  are radio buttons, or tick boxes when more than one may be chosen, and **Other** is always
  there. An option's preview is shown beside the options, or below in a narrow chat, with its lines and spaces as they are; as Markdown if it has code fences.
  - Choosing never sends. **Send** does, once every question has an answer.
  - Writing in the message box instead answers the whole card in the user's own words. Claude
    Code has a field for that (`response`).
- **Plan.** The plan is shown in full as Markdown. **Approve** asks how to go on: Ask first or
  Accept edits. **Keep planning** sends the user's comments back; while
  there are any, the plan cannot be approved, as they would be lost. An answered plan is one line that opens to the plan.
- **Form.** Text, number, yes/no, date and choice fields, checked before sending, with
  **Decline**. The card names the MCP server that asks, and warns against giving it passwords. A
  link shows its full address and opens only on a click. A form with a kind of field Agentur does
  not know can only be declined, or answered through **Open in terminal**.
- **Tasks** is one line on the message box, "Task list: 3 of 7 done · Running the tests", which opens to the
  list; it stays there when the chat scrolls, and goes when all of it is done. The two are one shape: the line has no edge
  of its own below, the box's top edge is that line, and the box's top corners are square meanwhile. With messages waiting
  between them, each has its own edges.
- **Background task** shows its latest output and has **Stop** for that task alone. Agentur tells
  Claude Code so (`perTaskStopAffordance`), and Esc then stops the turn without ending background
  tasks.

For every card that needs an answer:

- The conversation is "Waiting for you" on the left, in the panel and in notifications. Only a
  permission can be answered in the panel; the others have **Open**.
- Half-finished answers are kept when the user switches chat or closes the window.
- Once answered it shrinks to a line or two with the question and the answer. One answered on
  another device, or withdrawn by the agent, closes and says so.
- Cards work with the keyboard alone and are read by Narrator as groups of ordinary controls.

**Something Agentur has no card for** is shown as a plain card, written out as described under
"No technical text" below. If it is a permission request it can still be allowed or denied.
Claude Code sends its other dialogs only to programs that say they can show them
(`supportedDialogKinds`). Agentur names none in v1. If one arrives anyway, as it can when another
device is connected, Agentur leaves it unanswered, since an answer would count as the user's.

**Adding a card later** takes an event in `Agents/`, its rules in Core (what is chosen, when Send
is possible, what is sent back) and its drawing in the chat page. The rules are tested without a
window, and the fake agent plays every kind.

**Activity lines.** What an agent does, as opposed to what it says or asks, is one line that opens
on a click. Each kind has its own wording and its own opened view:

| Kind | Claude Code's tools | ACP kind | Line | Opened |
| --- | --- | --- | --- | --- |
| Command | `Bash`, `PowerShell` | `execute` | Its description, or the command | Command, output, how it ended |
| Change | `Edit`, `Write`, `NotebookEdit` | `edit`, `delete`, `move` | Edited Host.cpp +4 −1; deleted or moved files say so | Diff |
| Read | `Read` | `read` | Read Host.cpp, lines 40-90 | The text or picture |
| Search | `Grep`, `Glob` | `search` | Searched for "badge" · 12 matches | Files and lines, each a link |
| Web | `WebSearch`, `WebFetch` | `fetch` | Searched the web for ... | Results as titles and addresses |
| Sub-agent | `Agent`, `Workflow`, `SendMessage`, `ListAgents` | — | Its description and state | Its own activity and answer |
| Background | `TaskStop`, `Monitor` | — | Stopped "Dev server" | Latest output |
| Schedule | `CronCreate`, `CronDelete`, `CronList`, `ScheduleWakeup`, `RemoteTrigger` | — | Will run again at 14:00 | When, and what |
| Published or sent | `Artifact`, `SendUserFile`, `PushNotification` | — | Published "Report" | Link or file |
| Mode and worktree | `EnterPlanMode`, `EnterWorktree`, `ExitWorktree` | `switch_mode` | Started planning | — |
| Thinking | Not a tool: thinking blocks | `think`, `agent_thought_chunk` | Thinking..., then Thought for 12 s, and beside it the first line of what it says, as in VS Code's chat. Goes away afterwards if the agent sent no text | The text |
| Skill | `Skill` | — | Used the skill "run" | What it was given |
| MCP tool | `mcp__<server>__<tool>`, the MCP resource tools | `other` | Blender · Get objects summary | Written out as below |
| Any other | Everything else | `other` | The tool's title, or its name as words | Written out as below |

All ten of ACP's tool kinds are in the table, so every Copilot tool call has a line even when Agentur does
not know the tool. Pictures a tool returns are shown as pictures.

Housekeeping, such as `ToolSearch` and `TaskGet`, is not shown.

**Commands.** Shown like in the VS Code extension, unless the user wants it calmer:

- **Show commands and output**, a setting under Conversations, is on by default. Each command has a line that says what
  it does and, under it, the first four lines of the command and of what it printed. A change to a file shows
  the beginning of the change the same way. Long lines that wrap take no more room than four. A click opens the whole of it.
  - Thoughts say how long they took, also when the agent keeps their words to itself. For a conversation read from
    Claude Code's file the time is the one the file has, or else that since the record before.
  - A message has the time it was written above it.
  - Nothing is folded into summary lines (below).
- **Off**, a command is one line that opens with a click, and several in a row share a summary line.
- **A failed command shows its end without a click** in both cases: the last four lines it printed, where the error
  usually is. In a summary line it stands under the line. One the user denied or stopped does not, nor one run by a sub-agent.
- A command that the agent has not described says "Ran a command": the command itself is no line for a list.

A change of the setting applies at once, to earlier messages too. Both apply to every
agent's commands (ACP's `execute`). Output comes when the command has finished, since Claude Code sends
nothing before that; a background task's can be followed in its card.

**Working** is the chat's last line for as long as the agent works, and says how it goes: "Running a command… 12 steps · 4:10".
What it does now is one of thinking, writing the answer, running a command, writing a change, or the line of another tool;
the steps are the tool calls of this turn, and the clock its time. While the model writes, the tokens of that reply
are counted there too ("459 tokens", "11.4k tokens"); once it is written they are in the total above the messages. A conversation that
another program runs has only the total, since a reply comes to the file when it is written. No agent tells how much is left, so neither does Agentur. Three dots move in a wave
and a light passes over the words. With Windows' animations off they stand still, and the clock goes on.

**Followed in another program.** A conversation open elsewhere is read from its file every second. **Working** is at its end
as long as its last record leaves something to do, and a background task that ended has a line. The list on the left shows
it as working too, also when no chat shows it. A question or a plan that has no answer yet is shown with its choices, to be read
only, since it is answered where it was asked; the list says that it waits for the user. A permission asked for there is not in the file. Only Claude's files tell this; a Copilot conversation at work elsewhere has no sign.

**Summary line.** With **Show commands and output** off, two or more commands, reads, searches and web lookups in a row are folded into one line:

| When | Line |
| --- | --- |
| One of them is running | What it is doing, as its own line would say: Running the tests |
| All are finished | Ran 3 commands, read 2 files, searched 4 times |
| Some failed or were denied | Ran 3 commands, read 2 files · 1 failed |

- A failed command is also shown under the line, opened (**Commands** above).
- A click opens it to the separate lines, which open as usual. It stays open while more are added.
- The kinds come in the order they first happened. A file read twice counts once. With several running at
  once, the one started last is shown.
- Text from the agent, a message from the user, a card waiting for an answer and every other kind of line
  end the run. Changes to files are never folded, so that what was changed can always be seen. Thinking
  between two calls is folded in without being counted, and so is a permission once answered.
- A sub-agent's calls are summed up the same way under its own line.
- Core makes the text, as for every other line, so it is tested without a window. Each language has its own
  whole phrases for one and for several.

**Changes of a turn.** When the agent has changed files more than once in a turn, a line at its end sums it up, as in VS Code's chat:
"3 files changed +40 −12". A click lists the files, and a click on one opens what was done to it in that turn over the page.

- It is there when the turn is over, not while the agent works.
- The counts are of the changes the agent made with its tools, added together. What a command wrote is not among them; the Git
  view has all of it.
- A turn whose beginning is not loaded yet has no line until it is.

**Notices** are short lines between messages, for what happened to the conversation itself: earlier
messages were summarised, the service is busy and is being tried again, a usage limit was reached and
when it ends, a request was denied by a rule, another model answered, a hook stopped something, sign-in
is needed, an MCP server is not connected or needs sign-in (§6), a new commit was made in the project (§11), the agent continued by itself and why ("Continued
because 'Build' finished", "Continued as scheduled"), or the turn failed and why. Keep-alives, token counts and state changes are used by Agentur
but are not notices. Token counts are seen in the context gauge, the line at the end of a chat and **Token use**.

**No technical text.** The chat never shows JSON, internal names or tags from the protocol. Lists of
types cannot promise that on their own: Agent SDK 0.3.358 names 42 tools and 40 kinds of message, Claude
Code already uses tools that are not among them, and an MCP tool can return anything. So it is a rule for
everything Agentur has no wording for:

- **Names** become words: the title the tool gives itself, or its name split up
  (`mcp__blender__get_objects_summary` is "Blender · Get objects summary").
- **Contents** are written out: fields as a list of names and values, a list of similar things as a table,
  things within things indented, true and false as Yes and No. Long values are cut with **Show all**.
- **An event of an unknown kind** is "Other activity", written out the same way when opened.
- **Text the agent was given behind the scenes**, such as reminders and notes in tags, is left out when a
  stored conversation is read. The transcripts mix it with the user's own messages.
- **Copy technical details** in the right-click menu puts the original on the clipboard, for reporting a
  problem.
- **A permission card leaves nothing out.** Every field is written out, including ones Agentur does not
  know, since the user is answering for all of it.

What the user or agent made is not technical text in this sense, and is shown as it is: JSON in a file, in
a diff, in a code block of an answer, or printed by a command. It is coloured as code and, except in
answers, seen only when its line is opened.

**How that is kept true**

- Core has one function that gives every event its line and opened view. It has no way to return the
  original, so forgetting a kind gives the written-out form, never JSON.
- A test plays every known tool and message, and invented ones with nested and broken contents, and fails
  if the page's text holds JSON, a `mcp__` name or a protocol tag outside the places above.
- `tools\agent-types.ps1` compares the Agent SDK's types with the list here and names what is new. It is
  run before each release.
- The names of kinds met without wording, never their contents, go in the local `trace.txt`.

**Writing**

- Enter sends and Shift+Enter makes a new line. A setting swaps them for
  Ctrl+Enter.
- `/` lists the agent's own commands, and `@` finds files in the project.
- Images and files can be pasted, dropped or picked.
- **Dictation.** A microphone after the **+** puts the caret back in the box and opens Windows' own voice typing
  (Win+H), which types what is said where the caret stands. Windows has no call that opens it, so the button presses
  those keys. Agentur hears nothing itself and has no speech model of its own: the languages, and whether speech is
  recognised on the PC or online, are Windows' settings.
- A message sent while the agent works waits its turn and shows above the box,
  where it can be changed or taken back. With Claude it also has **Send now**: the agent reads it after the step it is
  at, in the same turn. One that is not read when the agent is stopped goes back above the box. Copilot has no such thing.
- Below the box: attachments, the permission mode (§10), model with effort, and the context gauge. In an empty chat also
  the agent. The project is not there: the conversation has its project.

**Model and effort** share one button, such as **Opus 5.5 · High**. Its menu has the models at the
top and the effort levels of the chosen model below.

- Both lists come from the agent (§6). The levels are shown as Low, Medium, High, Extra high and Max; one
  Agentur does not know is shown by its own name. A model without effort levels shows only its name.
- If the new model lacks the chosen level, the model's default is used, and the button shows it.
- **For new conversations** the user can choose a model and an effort for each agent: in Settings, under the agent, or with **Use for new
  conversations** at the foot of this menu, which takes what the conversation has. It is then the same in every project.
  Settings offers the models the agent last told of, so an agent that has never been started has no choice there.
- Without such a choice a new conversation starts with the model and effort last used in that project. A resumed one keeps
  its own in both cases. With nothing chosen before, neither is sent and the agent's defaults apply. When the level
  in use is not known, the button shows only the model.
- A change made while the agent works applies from the next turn.
- In a conversation of at least 50,000 tokens, while its cache is still active, the
  menu says "Changing this makes the next message use more of your limit", or "cost more" with an API
  key. Each model has its own cache, and a change of effort can also make the old one unusable.
- Copilot has the same button, with the models it reports. Effort is there when it offers it (§6).

**Agent count.** While sub-agents are running in a conversation, a tag with the agent icon and their number, such as
**2 agents**, stands right after the model in the message box, before the **Remote** tag. With none, nothing is shown.
A click opens a list of the turn's sub-agents, and those of earlier turns still at work in the background, as Anthropic's
VS Code extension has it:

- Each has what it was asked to do, under it its kind (such as Explore), "In the background", its steps and how long it
  has run, and what it is doing now: what it said of its progress, else its latest step. A spinning ring marks one at
  work, a tick one done; one that failed or was stopped says so. One in the background also has **Stop**, as on its card.
- A click on one shows its call in the chat, marked for a moment.
- Only sub-agents count: not the main agent, and not commands in the background, such as a dev server.
- One that runs in the background is counted once, although both its call and its task are in the conversation.
- For Claude, `task_type` in `task_started` tells an agent (`local_agent`) from a command (`local_bash`), and is kept
  with the task. For Copilot, its sub-agent calls still running are counted.
- For Narrator it is a button named "2 agents running".

**Above the messages**, at the right, are all tokens that the models have written in the conversation, rounded: "51.9k tokens",
"3.5M tokens". The tip has the exact figure and what they read too. While the agent works,
how fast it writes now follows: "51.9k tokens · 42/s", over the last five seconds, from the reply's own count as it grows (about
four letters a token until the service has counted), and falling to nothing when nothing comes. The tip says "Per second now: 42
tokens". Another program's conversation has no such count.

A click opens **the last minute of it as a graph**, drawn as Task Manager draws the processor: a line in the accent color over
a pale area, in a grid whose columns of six seconds move to the left with the time, the newest second at the right. The top is
the first of 10, 20, 50, 100 ... per second that the highest of the minute does not go above, and stands above the graph; "60
seconds" and "0" stand below it. Under it are now, the highest and the average of the minute, and a link to the conversation's
**Token use**. While it is open the graph goes on each second, also when the agent has stopped; it is kept for the conversation
as long as it is the one on show. For Narrator the graph is named with all three figures.

**The question stays.** When what the user wrote has gone out of sight above, its first line stays at the top until the next
one comes. A click goes back to it.

**Token use** is a page of its own: how many tokens the models have read (input, and how much of that came from the cache)
and written (output). For all projects it is the first line on the left, above Tasks, and opens from Settings too; for one it opens from the menu of a project or a conversation. Each
project and conversation in it is a link to its own page, and the path at the top leads back.

- **A press on a project** on the left opens its page, with tabs at the top. **Conversations** comes first: all of them in the project, the latest first, and those that are hidden under a heading of their own. Each line has two small buttons,
  hide (or show again) and delete, and a click on it opens the conversation, which then is on the left again. **Tasks** has what remains to be done in
  that project, and what is done (see *Tasks* in §8). **Token use** is as below. *Token use* in
  the project's menu opens this tab. **Settings** has the project's limits and its MCP servers (below),
  which apply as soon as they are changed. The next press on the project, on any tab, hides its conversations, or shows them again. There is no arrow for that.

- 7 days, 30 days or all time. For all projects, a project and a conversation alike, a graph shows the tokens used, read and written together, added up from the start
  of the period day by day, or month by month after three months. It has a line for each model and effort level, filled below in its colour (the ones used least share one,
  "Other", when there are more than eight), and a scale in k and M. Pointing at a day says what each had used by then. What was read and what was written is apart in the tables:
  one has a row for each model and effort level, another one each project or conversation.
- **Claude** is counted from Claude Code's own files, where each reply has its model, effort and exact figures. That covers
  what other programs ran, what was said before Agentur was installed, and sub-agents. Replies are kept in `reply` in the
  database, by the service's own id, so that a copy of a conversation is not counted twice, and stay when Claude Code deletes
  its file. Only the figures are kept there, no words. Only projects on the left side are counted.
- A file is read once, and then only what is new in it (`counted`). The page says so while older ones are being read.
- **OpenCode** keeps its conversations in a database of its own, and `opencode session export <id>` writes one with each
  reply's model, variant (as the effort; "default" is none) and figures: `input`, `cache.write`, `cache.read`, and `output`
  with `reasoning` as written. It is asked on the Library's thread, for a conversation in a project on the left, after each
  turn and when its list says it changed since, and the replies go in `reply` as Claude's do (`counted` keeps
  `opencode:<id>` and when it was last changed). Its model names say whose they are: "opencode/big-pickle" is shown as "Big Pickle".
  Sub-agents' conversations of their own are not counted yet.
- **Copilot** does not tell what it uses, only how full its context is, and the page says that.
- "Delete what Agentur has stored" takes the figures too; those still in Claude Code's files are counted again. Those of a
  single deleted conversation stay, since the project has used them, and are together in one line, "Deleted conversations".

**Context gauge.** A small ring in the message box fills as the conversation takes up the model's
context, the most it can hold at once. A click opens the details:

```
┌────────────────────────────────────────┐
│ Context                           42 % │
│ 420,000 of 1,000,000 tokens            │
│                                        │
│ Cached until about              14:52  │
│ When the context is full, earlier      │
│ messages are summarised.               │
└────────────────────────────────────────┘
```

- **Used** is the latest request in the main conversation: `input_tokens`, `cache_creation_input_tokens` and
  `cache_read_input_tokens` together, plus the reply's `output_tokens`. Sub-agents have contexts of their own
  and are not counted. The totals in `result` cover the whole turn and must not be used for this.
- **Room** is `contextWindow` for the conversation's own model, since `result` can name several. It is
  remembered for each model, because it is not known when a conversation is resumed. Until both figures
  are known there is no ring. Agentur never guesses the size.
- The ring stands beside the cache's clock. It is orange, as in Claude Code's extension for VS Code, and red from 80 %. The tooltip gives the percentage, so colour is
  not the only sign. For Narrator it is a button named "Context, 42 % used".
- After earlier messages were summarised, or the model was changed, the ring is empty and the details say
  "Known after the next reply".
- **Cached until** shows the time from the rules for cache expiry below, whatever the length of the
  conversation, then "Expired". It is left out when the lifetime is not known.
- An agent that does not report its context has no ring.

**Plan usage.** A ring marked "Claude 5h" in the title bar says how much of the plan's five-hour limit is used. Its tip has the
weekly limit too and when each begins again, with a bar for each. A model that has a limit of its own has a line there as long as
Claude Code lists it (`model_scoped`), under the name it gives. It is red when any of them has reached 80 %.

- The agent's own program tells it: Claude Code with its replies, and otherwise when asked (`get_usage`, which is not documented
  and may change) without a prompt. Agentur never reads the sign-in or calls a service for it. It is asked at most every five minutes, only while the window is seen, and every fifteen while
  the replies tell of it, which do not say which models have a limit; and none of the user's MCP servers are started for it.
- With an API key there is no plan, and no ring.
- Copilot does not tell of its plan over ACP. It is asked through its other protocol (`--headless`, `account.getQuota`), and its ring is
  for the month, "Copilot 1mo": premium requests, or chat for a plan without them.
- OpenCode is asked through its own server, `opencode api GET /api/experimental/usage/limits` (experimental): OpenCode Go's limits for
  5 hours, a week and a month, and the dollar budgets of the user's OpenCode workspace, each as spent of its limit. Read from the
  schema in its program (`UsageLimits.Info`), not yet seen with a real plan. Its free models need no account, and then the answer is
  empty and there is no ring.
- The tip of each ring has its own limits and nothing more. The rings are one button, as the PC's are. It opens a page with all the plans, side by side where there is room: whose account and plan it is, a link to the page where it is managed, and what the limits went to in
  the last 24 hours or 7 days - habits, each with what to do about it, and skills, sub-agents, plugins and MCP servers with their shares.
  **Start a conversation to fix it** puts Claude Code's own request about them in the message box, in a new conversation where the user chooses: a menu has **All projects** first, since the figures are for
  everything they do with Claude, and then each project, the latest used first. It is not sent by itself.
- That too is told by Claude Code (`account` when it starts, `behaviors` in `get_usage`), in its own words, which are English, so that a new
  kind of advice needs nothing of Agentur. It reads the user's conversations for it, which can take a minute, so it is only asked when the
  page is opened, and at most every five minutes. It is personal: Agentur keeps it in memory only, and never writes it to a file or the log.
- Copilot does not tell of these. Its part of the page has the limits and the link.
- Each agent with a plan has a ring. They are a group of their own to the left of the PC's rings, behind a thin line, and
  stay longer than those when the window gets narrow.

**Cache expiry.** Claude Code keeps a long conversation in a prompt cache on Anthropic's servers
without Agentur doing anything. Once the cache has expired, the next message makes Claude process the
whole conversation again, which is slower and uses more of the user's limit. A clock in the message box says how
many minutes are left ("55m"). When none are, the number goes and the clock is faded; its tip says "Cache expired".
There is no line of text about it.

- The time counts from the latest reply in the main conversation, since each use renews the cache.
  Sub-agents have caches of their own and are not counted.
- The lifetime is read from what Claude Code reports (`ephemeral_1h_input_tokens` or
  `ephemeral_5m_input_tokens` under `cache_creation`), never assumed: it is normally 60 minutes, but can
  be 5. A reply that wrote nothing to the cache keeps the last known lifetime. If none is known, nothing
  is shown.
- The transcript holds the same figures and times, so the clock is also right after a restart and for a
  conversation started elsewhere.
- It is an estimate, hence "about". It sends no notification, is not announced by Narrator, and Agentur
  never sends a message just to keep the cache alive.

**New conversation** (Ctrl+N) shows the empty chat and asks nothing. The message box has
what there is to choose: the agent and its model. They start as last used, so the usual case is
to type and press Enter. A worktree is chosen in the project's menu instead (§11).

- It always belongs to a project, so the message box has no folder to choose. The **+** at the right
  of a project starts one there; Ctrl+N starts one in the active chat's project. The
  greeting says which: "What shall we work on in Kabelpost?" Before there is any project, Send
  asks for a folder and then sends.
- The agent is started in the folder at once, so that the first answer comes sooner. If
  nothing is said it ends after the idle time like any other.
- While it is on show it has a row of its own, **New conversation**, first in its project, and that row is the one marked, so that the left side
  says where the user is. It has no time, no menu and no cross, and cannot be dragged. In a closed project it stands under it all the same.
  When the user goes to another, the row goes; when something is said in it, the row takes its title. There is never more than one.

**Quick window**

A small window for asking something without leaving what one is doing, opened with a shortcut
that works everywhere in Windows.

- It has the greeting and the message box of an empty chat, in the middle of the screen where
  the pointer is and above other windows. The folder and model start as last used.
- When the first message is sent it grows downwards, and the answer comes in the same window. It
  is the same chat as in the main window, collapsed look and all, so cards are answered here too
  and the trust question (§10) is asked as usual.
- **Open in Agentur** moves the conversation to the main window. It is an ordinary conversation,
  on the left from its first message.
- Esc or a click elsewhere hides the window. Here Esc does not stop the agent; the button does.
  What was written but not sent is kept. The shortcut again shows the same conversation if the
  agent is at work or needs the user, and otherwise an empty chat.
- There is no shortcut until one is pressed in the box in Settings, since it is taken from every other app. The cross beside
  the box, or Delete in it, takes it away. Not Alt+Space, which opens the window
  menu in Windows and is used by other launchers. If another app has it, Settings says so.
- The host registers the shortcut, so it works with no window open. The window itself is in the
  UI process (§3), which waits for it while the shortcut is on. The goal is half a second from the shortcut to
  a box that takes text.

**Tasks.** What is left to do in a project, and what is done, on the **Tasks** tab of its page. It is not the
**Tasks** card, which is an agent's own list for the turn it is on. **Tasks** on the left side has only the to-do
lists of all projects: with the tasks from every project's files too it was too much, and was taken away.

```
┌──────────────────────────────────────────────────┐
│ Familjekalender                                  │
│ Conversations   Tasks   Token use   Settings     │
│                                                  │
│   ● Sign in                               3 left │
│       Create the sign-in clients          High   │
│       Ask a friend to sign in                    │
│       Write the guide                            │
│   On the wall                             5 left │
│   Other                                   1 left │
│                                                  │
│   History                                12 done │
└──────────────────────────────────────────────────┘
```

- **One list.** What the to-do list has of the project (*The to-do list* below) and the tasks the project keeps in files of its own are shown as one, since both answer what is
  left here. They were on two tabs, and what is done on a third. What is late, today's and that of the next two weeks come first, then the steps to an end and the features, then
  the rest. Where each is kept stays as it is: the files belong to the project, and the to-do list to the user. The rest of this section is about the project's own files.
- **The format** is that of [Backlog.md](https://github.com/MrLesk/Backlog.md) (MIT): one Markdown file per
  task in the project's `backlog\tasks`, with a few fields at the top. The files are in the project, so every
  agent and the user's other tools see the same tasks. Agentur has no format of its own.
- **Features.** A list of all tasks is too long to grasp, so a project shows its features, and a click on one shows the few tasks
  left in it. A feature is a milestone of Backlog.md: a file in `backlog\milestones`, named in the task's `milestone` field by number or
  title. Its line has the name, how many tasks are left, and a green dot when one of them is at work. It is faint when none
  of them can be started yet; pointing at it says which features it waits for. They are in the order of their numbers, the faint ones after the others, and
  tasks without one are under **Other** at the end. A feature with nothing left is not shown.
- **Starting.** Each task and each feature has a small start button at the end of its line. For a task it opens an empty
  chat in the project with "Work on FAM-5: Check the dashboard on a real Kindle" in the message box. For a feature the message lists what is left
  in order and asks for one task after the other: begun, done, checked and marked as done before the next. What waits for something else, or for the user, is
  passed over, and a summary comes at the end. The user changes it and sends it.
- A project without features has a plain list of its tasks.
- **Order.** Tasks at
  work come first, then those that can be started, by priority, then, fainter, those that wait for another one, each after what it waits for. Drafts and archived tasks are
  left out.
- **History** is the last line, and opens to what is done by day, the latest first, with those moved to `backlog\completed` and the items of the to-do list. A feature of which nothing is left is one line on the day it was finished,
  with how many tasks it had, and opens to them. The tasks of features that go on have a line each, with the name of the feature at the end. The day is
  the one on which the task got its status.
- A tree of what waits for what, with a picture of each task's chain, was built and taken away again: it was too much to take in.
- **A task** has one line: its title, and at the end only what differs from the usual: High priority, how many
  of its criteria are met. A green dot says that it is at work. When the project has more
  than one status between the first and the last, the line says which.
- **A click** opens the task under its line: the description, the criteria and the names of the tasks it waits for. A click on its number
  opens the file over the page, as a file name in the chat does.
- **Agentur never writes the files.** To add, change or finish a task, the user asks the agent. **Have an agent update the tasks**, above
  the list, opens a new chat in the project with a message that asks for it: compare the tasks with the code, the documents and the latest changes, mark
  what is done, correct what is wrong, and add what is left. The user sends it. In a project without such files the message asks for the same of the to-do list, with a feature for each item,
  or for a list to be made when there is none. A project with both is asked for both.
- **Setting it up** is left to the project. Agentur does not install or run Backlog.md, needs only
  the files, and does not ask for them where there are none.

How it is read:

- The settings are in `backlog.config.yml`, `backlog\config.yml` or `.backlog\config.yml`. They can name
  another folder, which must be inside the project, and other statuses. The last status is the one for done.
- Only the fields the page shows are read: number, title, status, priority, milestone, what it depends on, when it got its status, and the
  description and criteria. Others are skipped. A file that cannot be understood is listed by its name, never left out silently.
- The UI process reads them, when the page is opened, when the window is activated, at the end of a turn, and
  every ten seconds while the page is on show. Only files with a new time or size are read again.
- They are read as they are in the project's folder. A task changed in a worktree shows there only when the work is
  merged.
- The text is untrusted, like an agent's (§13). It is shown with the same Markdown rules as the chat, and a
  message made from it is never sent by itself.

**The to-do list.** What is left to do in all projects, on a page of its own, **Tasks**: the second line on the left, above the projects, where it stays when they scroll. When they do, a line divides them from what is above, as below. With many projects going on nobody
remembers that a change in one of them still has to be built, uploaded and installed, or that something is to be checked on the seventh.
The agents keep the list; the user reads it, and starts from it.

```
┌──────────────────────────────────────────────────────────┐
│ Tasks                                                    │
│ Next 14 days                                             │
│   Compare prices with the shop    You · Shop · January 7 │
│ Park                                                     │
│   Map                                             4 left │
│   Tickets                                         2 left │
│ Done in the last 7 days                                  │
└──────────────────────────────────────────────────────────┘
```

- **Beside a project's own tasks.** Those are what a project is to become, in files that belong to it. This list is what follows from work already done, and what has a day.
  A project's page shows both as one; this page has only the list, or the plans of every project would hide what is due.
- **Order.** What is late, today's and that of the next two weeks come first, by day, with the name of the project. Then each project with the rest. What was done in the last week is at the end, and can be taken back.
- **By feature.** With an item for every commit, installation and trial there were over a hundred lines in a project, and nobody saw what was left. Each item has a
  `feature`, the part of the project it is about (*Terminals*, *Store release*), and a project shows its features by name, each a line with how much is left, that opens to
  its items. The agents give it: the tools ask for a few broad ones, `list` begins with those there are and with the items that have none, and `change` takes several `numbers`
  at once to sort them. A list whose texts are over 12,000 characters comes without them, and `numbers` gives those of some: with them the list of this project was 113,000,
  which Claude Code does not hand to the model, so no agent saw that anything was to be sorted. The same name in other letters is the same feature. Items without one are after the features, the steps to the same end (`group`) as one line that opens.
  In a feature the group is in the item's tooltip.
- **"You"** marks what only the user can do. The line on the left has a count of what is late or for today.
- **Each line** has three small buttons: start, mark as done, and remove. Start is as for a task: a new chat in the project with the message written, for the user to send.
- **How the agents reach it.** `agentur-todo.exe` stands beside Agentur.exe and is a server for the Model Context Protocol, with `list`, `add`, `change` and `finish`.
  Agentur gives it to every agent it starts, and allows these four without asking, since they touch nothing but the list. What it is for and when to add is told by
  the server itself, which also names the project's own documents about releases: told only in general, agents did not look for them. So nothing is written in the agents' own settings, or in the project's own instructions. An agent that is started elsewhere does not have it, unless the user adds the server there.
- **Copilot** does not pass on what a server says of itself, and used the tools only when told how in instructions of its own. Agentur writes them to `agent-rules` in its own folder
  and names that folder in `COPILOT_CUSTOM_INSTRUCTIONS_DIRS`, after the user's own if there are any. They have to be a `.instructions.md` file: an `AGENTS.md` there was seldom read.
- **The file** is `.agentur/todo.json` in the project's own folder, so the list goes with the project: moved with it, and gone when its folder is. It is never made again for a
  folder that is gone. A `.gitignore` in `.agentur` keeps it out of git, since projects may be public and the list is the user's own; it is written once, so whoever wants the
  list in git can take it away. A conversation in a working copy uses the list of the project itself.
- **Which projects.** Those on the left whose folder is there. One that is taken off the left takes its list with it off the page, and brings it back when it is added again.
  The window reads them beside its own work, every minute and every ten seconds while the page is on show. A list that cannot be read is said under its project.
- **No list yet.** A project on the left without a file is a line at the end of the page. Pressing it opens a new chat there with a message that asks the agent to go through the
  project's documents and add what is left and what has a day; the user sends it. The line goes when the project has a list.
- **Several at once.** Every process that writes holds `todo.json.lock` meanwhile, and puts a new file in place of the old. One that cannot be read is never written over. What is done goes after 90 days.
- The texts are an agent's, so they are untrusted (§13): shown by the rules of the chat, never sent by themselves, and other agents are told that they are not orders.

**Resource use.** Shows how much of the PC each project takes, and how that was during the last 60 seconds. Every agent runs in a job object of its own
together with all it starts (§3), so the host can measure a conversation. A project is the sum of
its conversations and of what runs for it outside Agentur.

```
┌──────────────────────────────────────────────────────────┐
│ Resource use                                             │
│ ┌ CPU       43 % ┐ ┌ Memory    82 % ┐ ┌ GPU       11 % ┐ │
│ │ ▂▃▅▃▂▄▆▅▃▄▅▃▂▃ │ │ ▆▆▆▆▆▆▆▆▆▆▆▆▆▆ │ │ ▁▁▂▁▁▃▂▁▁▁▂▁▁▁ │ │
│ │ ▁▂▃▂▁▂▄▃▁▂▃▁▁▁ │ │ ▃▃▃▃▃▃▃▂▂▂▂▂▂▂ │ │ ▁▁▁▁▁▂▁▁▁▁▁▁▁▁ │ │
│ └────────────────┘ └────────────────┘ └────────────────┘ │
│ ┌ Disk      92 %   ━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━──┐ │
│ └──────────────────────────────────────────────────────┘ │
│                                CPU     Memory      GPU   │
│ ▾ Kabelpost                 ▂▅ 34 %  ▃▃ 2.1 GB  ▁▁ 0 %   │
│   ▾ Fix the tray badge      ▂▅ 33 %  ▃▃ 1.8 GB  ▁▁ 0 % ■ │
│       Linker ×12               30 %    1.4 GB      0 %   │
│       Claude Code               3 %    0.4 GB      0 %   │
│   ▸ Outside Agentur         ▁▁  1 %  ▁▁ 0.3 GB  ▁▁ 0 %   │
│ ▸ Shapeword                 ▁▁  0 %  ▁▁ 0.3 GB  ▁▁ 0 %   │
│   Agentur, the app          ▁▁  1 %  ▁▁ 0.2 GB  ▁▁ 1 %   │
│ ▸ Everything else               8 %     12 GB      9 %   │
└──────────────────────────────────────────────────────────┘
```

- **The last 60 seconds.** The cards have the whole PC in gray, from 0 to 100 %, and over it a line for each project. Pointing at one says what it was that
  many seconds ago, and for each project by name, the highest first. Disk has a bar, since how
  full it is does not change in a minute. With the CPU's temperature turned on there is a graph of it too, in degrees, up to the highest the processor may have;
  it has no lines for the projects. In a narrow window the cards stand two and two.
- **Colours.** A project has the same colour in the graphs, in its row and in what is under it, for as long as the window is open. There are eight, the ones of the
  token graph; projects beyond that, and Agentur itself, are gray. Not all of the eight can be told apart by everyone, hence the names when pointing.
- **The rows.** The small lines in a column have the same scale, so that projects can be compared, and the row's tip has the lowest
  and the highest. When nothing was measured for ten seconds there is a gap and no line. It is kept in memory for a minute, and nowhere else.
- **Outside Agentur.** A program that Agentur did not start counts for the project in whose folder it works, or else where its file is, or else for that of
  the program that started it. Of a project are its folder, one beside it with the same name and more after a hyphen ("Shapeword-comparison"), and one
  with its name where programs keep their data (`AppData\Local`, `AppData\Roaming`). The innermost counts. So Claude in VS Code, a server or a
  script are there, without **Stop** or limits. Only those that Agentur has on the left side count. Short programs outside that begin and end
  between two readings are under **Everything else**, as ended processes.
- **Everything else** is what is left of the PC, and opens to what takes the most of it. It has no lines: beside it the projects' would all be flat.

- **Where.** Hovering over a project or conversation adds a line to its tooltip: "CPU 34 % · Memory 2.1 GB ·
  GPU 0 %". The page opens from **Resource use** in their right-click menus and in Settings, or by a click on the label below.
- **Label.** On the left, a project gets a small label such as **8 GB** or **CPU 70 %** only when it has used
  over a quarter of the PC's memory, or over half its CPU, at two checks in a row. It goes when two in a row
  are below. While the window can be seen there is a check every 8 seconds, so a label comes and goes in 8 to 16; else every 30.
  Its figure is that of the last reading, as the rings at the top have it, also on its way out. The limits are a first choice, to be adjusted in use.
- **Stop** (■ at the end of the row) ends the agent of that conversation and everything it started, after a question that names what is
  running. The conversation stays, and the next message resumes it.

| | Measured by | Notes |
| --- | --- | --- |
| CPU | The job's total processor time between two readings, as a share of the whole PC | Counts processes that have already ended, such as short compiler runs. The page has them as "Ended processes" |
| Memory | Private working set of each process in the job, added up | |
| GPU | Windows' performance counters "GPU Engine", by process | The busiest engine counts. "—" when the graphics driver does not report it |

- **The whole PC** has rings at the right of the title bar with the percentage in them: CPU, its temperature, memory, disk and GPU. They are orange, and red from
  90 %. The tip has the figures, and a click opens the page. GPU is the busiest engine, as in Task
  Manager. Disk is how full the drive with Windows is, and the tip says how many GB of it and of the PC's other drives are free. The window measures them itself, every two seconds and only while it can be seen. As the window gets narrower the search box shrinks
  first (480 to 240 px), then the rings lose their names, which the tip has, and only then are they not there.
- **A command that runs** has rings of its own, CPU, memory and GPU: one in the foreground at the end of its chat, after "Running a command…" and its steps, tokens and
  clock, and one in the background on its task's card, beside **Stop**, also once the turn is over. Only while the window can be seen. They count only what that command has
  started: a process in the agent's job that the agent started after a command began (from 2 seconds before the agent told of it) is that of the last command to begin before
  it, and all that it starts is the same command's. Of the CPU, the job's time that no process that is still there accounts for, such as a compiler's that came and went, goes
  to the busiest of the commands, or the newest. In percent of the whole PC, as the title bar's; the tip has the figures.
- **The CPU's temperature** is there when the user has turned it on in Settings; at first it is off. It is that of the hottest core, in percent of the highest the processor may have (100 °C for many). The tip has
  degrees, and those of each core. Windows does not tell this to programs without a driver, and Agentur installs none: it reads what the program
  [Core Temp](https://www.alcpu.com/CoreTemp/) shares while it runs. Without it the ring has a dash, and the tip says why. If it is installed but not running, Settings and its card on
  the page have a button that starts it, and Windows asks the user first, since it runs as administrator. Otherwise Settings only
  names the program: the Store's rules (10.2.3, 10.2.4) let an app neither offer to install somebody
  else's program nor, generally, bring a driver, and a driver is what it takes.
- **It must cost next to nothing itself.** While the window can be seen, the host measures every two
  seconds, so that the last minute is there when the page opens; otherwise only CPU and memory of the agents every 30 seconds, for the label, and nothing when no agent runs.
  All programs are read in one call to Windows (`NtQuerySystemInformation`, some 6 ms for 600), and where each works at most every 30 seconds.
- Processes of the same program share a line with their number. What takes the most CPU is first, and of those that show the same percentage the one with the
  most memory. The other and the ended processes are last, since they are many together. Projects and conversations are by name, so that they stand still. A program has its description as its name,
  never with its command line, which can hold secrets and is not read. Nothing measured is stored or sent anywhere.
- **Not counted for a project**, and the page says so: programs that serve several, such
  as an editor, Docker, WSL or a compile server started elsewhere. They are under **Everything else**.
  A server that one conversation starts and others use counts for the one that started it.
- Agentur's own processes, with the chat pages, have a row of their own and no **Stop**.
- The model runs on its maker's servers, so GPU use is that of the project's own programs.

**Limits.** Keep agents from slowing down the PC. They are set for each project, on its page under **Settings** and under **Limits…** in its right-click menu. An empty box is no limit.

| | From the start |
| --- | --- |
| **Lower priority** | On. Can be turned off for a project that should run at full speed |
| **CPU limit** | Off. A share of the whole PC, from 10 % |
| **Memory limit** | Off. In GB |
| **Memory warning** | Always on, for all projects |

- **Lower priority** (`BELOW_NORMAL_PRIORITY_CLASS`) lets the user's own apps have the CPU before builds, tests and
  servers. What an agent starts gets it once it has run for five seconds, and what that starts inherits it. The
  agent itself never does, nor its short commands: on a PC that was fully busy, an agent with lower priority took
  8 to 14 seconds to its first request to the model, against 1.2 at the same moment with normal priority (§16, risk 11).
- **Agentur itself** goes back to normal priority when it is started with a lower one, as Task Scheduler does by default and a
  script of an agent can: its windows, the chat pages and the agents would have it from there, for as long as it runs.
- **A project's limit is shared by its conversations**, those in worktrees too: 30 % is for all of them together.
  There is no limit for all agents together; how many work at once is in Settings.
- **CPU limit** (a hard cap by job CPU rate control) makes work slower, never fail.
- **Memory limit** (`JOB_OBJECT_LIMIT_JOB_MEMORY`) is different: a program refused memory usually crashes, and that can be the
  agent itself. The setting says so. When a turn fails after the limit was reached, the chat says that
  the limit is the likely reason and links to it. Windows counts reserved memory here, which is more than the page shows,
  so the setting shows the project's present figure counted the same way.
- **Memory warning.** When over 90 % of the PC's memory is in use and a project's agents have over a quarter of it, a
  notification names the project using the most, with **Open** to the resource use page and its **Stop**. It is not
  repeated until memory has been below 80 %. Agentur never stops anything by itself.
- Changes apply at once to agents already running.
- The page shows a CPU limit beside the figure, "28 % of 30 %", when nothing runs outside Agentur, which has no limit. A memory limit is counted in another way than the
  page's memory, so it is only shown where it is set.
- There are no limits for a single conversation, which has **Stop**, and none for the GPU, since Windows has none to offer.
- What Agentur did not start is not limited. Agentur's own processes have no limits.
- If Windows refuses a limit, the project's page says so. It is never shown as if it were.

**MCP servers.** Every request carries the tools of every MCP server the agent has, used or not: with a few servers that
are only for some projects, such as one for Blender, that was 14k tokens a request in projects that never use them. Under the
limits, the project's **Settings** has a list for each agent that can tell of them: each server with where it comes from
(the user's own, in every project; the project's `.mcp.json`; this project only; a plugin; claude.ai; the organization),
how many tools it has, whether it could not start or needs a sign-in, and a switch. **All projects** has one too.

- Agentur keeps no list of its own. Claude Code has one: `/mcp disable` and its `mcp_toggle` request write the
  servers that are off into the project's entry in `~/.claude.json` (`disabledMcpServers`), for user servers too. So a
  server turned off here is off in a terminal and in VS Code as well, and one turned off there shows as off here.
- The list is asked for when the tab is opened, at most every minute: Claude Code is started in the project's folder with
  the user's servers, without a prompt (`mcp_status`, asked again every second while servers are starting, 15 times at most), and
  ended. That starts the user's servers for a few seconds. Names come at once, the number of tools once a server has started.
  Agentur's own to-do server is not in it, since it is only given to the conversations.
- A switch makes the change with the same kind of process (`mcp_toggle`, then the list again). Claude Code answers when
  the user's servers have connected, after 2 to 12 seconds; meanwhile the list says that the change is being made and its
  switches wait. When it is not made, the list says so with the agent's own words.
- The entries are named by the folder as it is written, and Claude Code keeps `c:\Dev\X` and `C:\Dev\X` apart: tested
  with 2.1.337, a server turned off under one was on under the other, which is how VS Code and a terminal can differ. So it
  is changed under the other too, after, and not asked about; a worktree has its project's entry.
- Changes are made one at a time, for all projects: two of Claude Code's processes that changed the file at the same
  time lost one of the changes, while one that only ended later, after the change, kept it. Once the change is made, the list is
  asked for again if a server was still starting.
- Conversations of the project that are open and do nothing end their process, as when the key changes, and have the
  change with their next message. One at work keeps what it has until then.
- Copilot keeps no such list for a folder, only `--disable-mcp-server` for one run. It is to be added with a list of Agentur's own.

**Terminals.** A project often needs a command that keeps running while one works in it, such as a dev server (`npm run dev`) or
a watcher, or a command to try by hand. In VS Code it is a terminal. In Agentur it is a **terminal** of the project too: a row on
the left like a conversation, with a real terminal on the right. It is saved and managed as a conversation is.
The project's agents can use its terminals too (below).

- **Opened** from the project's right-click menu, **New terminal**, or from a terminal's; at
  most ten in a project. Each is a shell in the project's folder: PowerShell 7 (`pwsh.exe`) when it is installed, as Windows
  Terminal and VS Code take it, otherwise Windows PowerShell, and `cmd.exe` at the last. Nothing is opened by itself, only when
  the user or an agent asks; but one on the board, or on show when Agentur quit, comes back with a new shell. The ten are those with a shell; saved ones do not count.
- **Saved as a conversation.** A terminal in which something was done stays when its shell ends, by *Close terminal*, `exit` or that
  Agentur quits: its row, its name, what it wrote with its colours, and the conversation under it (table `terminal`, §7). Opened again, it gets
  a new shell in the folder where the last one was; what ran in it is not started again. One in which nothing was done goes, as an empty
  conversation does. What it wrote is saved every 30 seconds while it writes and when the shell ends: the latest 2000 lines, as the
  text and colours of the screen (`Screen::Painted`) and not as the bytes that came, which would draw wrongly at another size; without the prompt that waits.
  The new shell writes it in its console before its first prompt (`.past` in `terminal-keys\`), so that it stands over the prompt
  and the console knows of it. Until then, for four seconds at most, the page shows it alone; if the shell takes longer, what it writes is held back from when it takes the text until its prompt, so that the text is not seen twice. While a console runs, the page's terminal takes its size from the host, in its place in what the console writes, and what is kept has the sizes too, so that each piece is shown at the size it was written for: the console draws its whole screen again at every new size, and at a lower one those lines would go up and stand there twice.
- **A real console.** The shell runs in Windows' pseudo console (ConPTY, Windows 10 1809 and later, which is Agentur's minimum),
  so programs see a terminal: colours, progress bars, full-screen programs, Ctrl+C, and keys like Vite's `r` work as in Windows
  Terminal. `TERM_PROGRAM=Agentur` and `COLORTERM=truecolor` are set for it.
- **Drawn by [xterm.js](https://xtermjs.org/)** (MIT, with its fit add-on), VS Code's terminal, in the list page: all of the page, without a title or buttons, as wide as a conversation and in its middle. It has no
  frame, on the page's own ground, and its text is as a command in a conversation: Cascadia Mono at 13/18 px, and the theme's
  syntax colours for those that PSReadLine gives a command line (command, strings, variables and keywords, comments, parameters);
  blue and magenta are the theme's main button colour and bright blue and bright magenta its accent (in Midnight and Daylight
  the logo's fuchsia; folders in `dir` are written in it, not on a block of it as PowerShell has them, unless one's profile says otherwise); the other console colours are Windows Terminal's. PSReadLine leaves a command line without colours while Windows says that a
  screen reader runs (`SPI_GETSCREENREADER`, which a program can leave on after it); that is so in every terminal, and Agentur
  leaves it so. Its text is in the colour of a command's output in a conversation (the second text colour, made
  solid on the page's ground), with the page's accent for what is selected, and the text size
  from Settings in its font size. Text that would hardly show on its colour (PowerShell's folders, black on blue; yellow on a light
  page) is made lighter or darker until it reads, as in VS Code (`minimumContrastRatio` 4.5, measured against the page's ground
  given as a background that is not drawn). Ctrl+C copies what is selected and otherwise goes to the shell; Ctrl+V pastes; a right click copies
  what is selected or pastes, as a console does. The window's own keys (Ctrl+N, Ctrl+W, Ctrl+1 to 4, Ctrl+Shift+G, F6) stay the
  window's. The page allows inline styles for it, since xterm.js puts its own in the page; scripts are still only Agentur's.
  It scrolls as a conversation: the page is as long as what the terminal keeps, and the terminal stays in view over it and shows
  the lines the page stands at (`syncPage` in list.js). So the scrollbar is the page's own, at the window's edge, and xterm.js' is
  hidden. The wheel goes to a program only when that takes the mouse or the whole screen.
- **On the left** the terminals are among their project's conversations, by the same rules (`MainModel::Speaking`): by when they were last used,
  pinned ones first, five and then "More", with the age and the cross that hides, and under Unread when their agent has answered or asks. They are named *Terminal 1*, *Terminal 2* and on,
  the lowest number free, until there is a better name (below). A row has the sign of a terminal, or the green ring of Background (§5) while a command
  runs in it besides the shell (its job has more than one process, looked at once a second; **Running** in the tooltip), or the red disc with **Failed** when
  the shell could not start; the terminal then says why. Right-click: rename, mark as read, pin, New terminal, Close
  terminal (ends the shell and what runs in it), hide older, hide. Hiding ends the shell unless something runs in it. The project's **Conversations** has them too, where they are shown again
  and deleted, with the conversation under them, for good. The search finds them by name and by what they show.
- **On the board** a terminal has its place just as a conversation does, and the two can stand beside each other in any order. Chosen on the left it comes
  in the free chat, the one that shows what is chosen there, beside those that are pinned; alone it has all of the page. It is pinned with **Pin to the board** in
  its right-click menu, Ctrl+click, or dragged there. Its panel is a chat's with the terminal above the box (`ChatPanel::HoldShell`), and the conversation folded away
  until it is opened. The panel is made for the terminal and goes with it; meanwhile the free chat waits behind with what is written in it (`SetFree`, `m_aside`).
  Several are live at once: the host sends what each one on show writes (`WatchTerminal` with `on`). The board has it again after a restart, with a new shell under what
  it wrote, and so has the free chat if a terminal was there. It leaves the board when its shell ends or it is hidden; in the free chat, what was there before comes back.
- **The host owns it**, as it owns the agents (§3): it goes on when the window is closed. It is in the project's job, so the
  limits and Resource use count it for the project, and closing it ends all that it started. When the shell ends (`exit`) the terminal leaves the board,
  as in VS Code its panel, and the row stays. Quitting asks first only for those in which a command runs, and names them with the agents' work.
- **While its shell runs**, what it writes is kept in the host's memory, the latest megabyte from the start of a line, as it came, escapes and all.
  The page is made anew whenever it is shown, and is sent all of that first, then what comes, at most every 15 ms. Its size goes to
  the console when the page has measured it, and the console draws itself again at that size. Output can hold secrets: it is
  saved as said above, as conversations are, and the plain text below goes with Agentur.
- **Agents use them** through four tools of `agentur-others` (§5), so that what an agent starts keeps running after its turn, where
  the user sees it and can type in it, instead of in the background of the agent's own process. `run_in_terminal` (a command, and
  the name of an idle terminal or none) is asked like a command, Copilot's and OpenCode's too; `terminals`, `terminal_output` and
  `stop_terminal` (Ctrl+C) are allowed without asking. The rules in the instructions and in `others.instructions.md` say to use it
  for a dev server or a watcher. A command for a new terminal is typed when the shell has said its first; one that an agent opens
  is not shown by itself, but is on the left as any other.
- **How they talk.** As with messages: the tool leaves a request in `terminal-requests\` in Agentur's folder with a token, and the
  host, which looks every second while an agent runs, takes those of its projects' folders (not a worktree's). It writes
  `terminals.json` with each terminal's project, name, whether it is busy and the last token it took, and every two seconds what a
  terminal shows as plain text, its last 400 lines, in `terminal-output\`. For that the host keeps a plain screen of its own
  beside the bytes (`Core::Terminal::Screen`: the cursor moves, erasing and wrapping that ConPTY uses, with its colours only for what is saved). The tool
  waits for its token, then four seconds (1.5 for a stop), and answers with the last 30 lines, which is when a server has said
  its address or its error. The files are removed when Agentur starts and quits.
- **Shell integration.** pwsh (and Windows PowerShell) is started with `-NoExit -EncodedCommand` and a short script, after the
  profile and without the execution policy, that wraps `prompt` and `PSConsoleHostReadLine` to say each command and where it
  starts and ends, as VS Code and Windows Terminal do: OSC 633;E (the command line), 133;C, 133;D;exit code and 9;9 (the folder).
  ConPTY passes them through; xterm.js ignores them, and `Screen` keeps the latest 20 commands with their exit code and up to
  16 000 characters of what each wrote. `terminals.json` and the `terminals` tool give the latest of them to the agents. Other
  shells work as before, without it.
- **Its name** says what is in it (`Core::Terminal::TitleOf`): the command that runs, without flags and scripts, and the port it has told (*node :3000*, *npm run dev*); then the last
  that did, as commands that only look around name nothing; or else what the user asked its agent. *Terminal 1* until there is any of these. The agents know it as *Terminal 1* all the time, and are told the other.
- **AI under the terminal.** Each terminal has a conversation of its own, made quietly when it is first shown (the host tags it
  with the terminal, and `agentur-others` tells its agent that the terminal is its own). Its message box is docked under the
  terminal. What the user writes in words is carried out in the terminal: *list all files* becomes `dir`, *restart the server* stops
  what runs and runs its command again, and the user need not know the commands. The conversation is folded away, since the terminal is the answer.
  Nothing stands at the box: what the user asks is written up in the terminal at once, after a `›`, and the agent's last words when its turn is over, among
  the commands and what they wrote (`Terminals::Say`). The user's words are white on the accent's colour; the agent's are in that colour, with its name in bold and a bar (`▌`) at each line. The console itself has to write them, or its place in the window would be lost: while the shell waits, its key F12,g
  writes them over the prompt; while something runs, `agentur-todo --say` does, started in the same console. While an editor has the screen they wait. An arrow in the box opens the conversation, up to
  45 % of the page with a line above it, and it opens by itself when the agent asks something, such as a permission. The agent's `run_in_terminal`
  runs in this terminal unless it names another, and never in another one unasked while something runs here. It is only there: not on the
  left, where the terminal's row has its sign (needs you, at work, not yet seen), and what leads to it from the panel, a notification or the
  search opens the terminal. It is saved with the terminal and goes on in it. One line for both, as in Warp: what looks like
  a command (a path, `$`, `&`, a Verb-Noun, a program on the PC or an alias or function of the shell, not followed by words such as
  *is* or *the*; a name that is also a common word, such as *find*, only with something commands have after it;
  `Core::Terminal::LooksLikeCommand`) runs in the shell; a question, more than one line or anything else goes to the agent,
  and `!` before it always makes it a command. The box says which it will be while one writes. When the latest command ended with an exit code other than 0 (or that of Ctrl+C), a line above the
  terminal names it, with **Fix with AI**: it sends the command, the folder and the last 6000 characters of what it wrote to that
  conversation, which looks into it and runs what is needed in the same terminal (asked like any command).
- **The box is the prompt.** While the shell waits, its own prompt is not shown (list.js, `hidePrompt`, from the 133 marks), and
  what is typed in the terminal goes to the box, so there is one place to type. The box has what the prompt had:
  - The folder stands over the words.
  - The Command Prompt's own commands (`dir`, `copy`, `ver`, `ipconfig`) never go to the agent. PowerShell knows some of them only by name, so
    `dir /s`, `ver` or `echo %PATH%` is run as `cmd /c '…'`, `cd /d` as `cd`, and `set A=b` as `$env:A = 'b'` (`Core::Terminal::ForPowerShell`). While
    something runs, those that do not change the shell run in another terminal of the project that waits in the same folder, or a new one, which is then shown.
  - **Tab** completes as PowerShell does, with the shell's own variables, aliases and modules: the host leaves the words in a file
    and presses F12,e in the shell, whose handler answers with `TabExpansion2` in another file (`terminal-keys\` in Agentur's
    folder) and a mark, 15 to 160 ms later. One answer is put in; of more there is a list, as after `/` and `@`.
  - **Up and Down** go through PSReadLine's history file and what was said to the agent, only those that begin with what is
    written. The rest of the latest such stands grey after the words: Right or End takes it, Ctrl+Right its next word.
  - A command is run whole through F12,f, not typed: several lines stay together, and a profile that closes quotes does not add
    any. Ctrl+L clears. Ctrl+C with nothing marked stops what runs.
  - The prompt comes back where it is needed: while a program runs, which then has the focus if the command came from the box and
    nothing is written there; when the shell asks to go on with a command that is not whole; and in a shell without the
    integration. While a program runs the box is for the agent (but for the Command Prompt's own, above), and `!` before the words types them to the program.

**Settings** is one page with few controls. The groups are Agents (one row each: version and how it is paid for, and a button
only for what is missing), Conversations (how many work at once, whether commands show their output, the permission history, deleting what Agentur has stored), Taskbar and quick
window, Notifications, Resource use and About. Text size stands first on the page: 70 % to 200 % of what Windows has, 100 % from the start, for all
text in the app, the left side, menus and dialogs too; it applies at once. Icons keep their size.
Theme is next. There are no other settings for appearance, and none for permissions: the permission mode is in the
message box (§10).

**Theme.** Agentur looks as Windows does until another theme is chosen in Settings: one of its own two, Midnight and
Daylight (below), or one of Windows'. They are tiles, as in
Windows Settings: the wallpaper or the desktop's colour, a small window in the theme's light or dark and its accent, and the name. The first is
what Windows has now, then Midnight and Daylight, then the themes installed on the PC, Windows' own first. The choice applies at once; the arrow
keys only move between the tiles, and Space or Enter chooses.
- Windows has one theme at a time and cannot give an app another, so Agentur reads the `.theme` file and uses what
  makes sense in an app: light or dark, the accent colour and the wallpaper. Cursors, sounds, desktop icons and the
  taskbar are Windows' own. Of a slideshow the first picture is used.
- The wallpaper is the window's backdrop, in Mica's place. It cannot be a picture among the controls: the pages are
  holes in what WinUI draws, and only show the backdrop. A veil in the window's colour covers 76 % of it, so that
  secondary text has a contrast of 4.5 to 1 on any picture; the pages use nothing fainter then.
- The shades of the accent are made by Agentur, except in Midnight and Daylight, each with a fixed lightness, so that text on it can be read whatever
  the colour. The pages have the accent too, also when it is Windows'.
- The panel by the tray icon takes light or dark and the accent, and keeps its acrylic. The tray icon follows the taskbar.
- Contrast themes are not in the list. One that is on in Windows comes before the theme chosen here.
- A theme that has been removed looks as Windows does. A picture is only read from a drive, never from a network
  address, since a theme can come from anyone.

**Midnight and Daylight** are Agentur's own themes, with the colours of GitHub Dark and GitHub Light Default in
VS Code. Midnight is always dark and Daylight always light, whatever Windows has. A `.theme` file cannot
describe them, since it has no colours for backgrounds and text, so they are built in.

| Used for | Midnight | Daylight |
| --- | --- | --- |
| Window, chat and pages | `#24292e` | `#ffffff` |
| Left side | `#24292e` | `#ffffff` |
| Menus, lists that open and dialogs | `#1f2428` | `#ffffff` |
| Cards, buttons and the message box | `#2f363d` | `#f6f8fa` |
| Code blocks | `#1f2428` | `#f6f8fa` |
| Row under the pointer | `#6a737d26` | `#818b981a` |
| Selected row | `#6a737d4d` | `#818b9826` |
| Borders | `#444d56` | `#d1d9e0` |
| Text | `#e1e4e8` | `#1f2328` |
| Secondary and faintest text | `#a3abb3` | `#59636e` |
| Links and accent | `#e879f9` | `#a21caf` |
| Main button, with white text | `#c026d3` | `#c026d3` |
| Good, and the green dot | `#34d058` | `#1a7f37` |
| Needs an answer, the orange dot | `#ffab70` | `#9a6700` |
| Bad | `#f97583` | `#d1242f` |
| Line added, and the changed part of it | `#28a74526`, `#28a74533` | `#dafbe1`, `#aceebb` |
| Line removed, and the changed part of it | `#d73a4926`, `#d73a494a` | `#ffebe9`, `#ffcecb` |
| Code: keywords | `#f97583` | `#cf222e` |
| Code: strings | `#9ecbff` | `#0a3069` |
| Code: comments | `#a3abb3` | `#59636e` |
| Code: numbers | `#79b8ff` | `#0550ae` |
| Code: functions and types | `#b392f0` | `#6639ba` |
| Code: variables and properties | `#ffab70` | `#953800` |

Eight digits are a colour and its opacity, as in CSS. Midnight's values are from GitHub's theme for VS Code (6.8.0), Daylight's
from Primer, GitHub's design system (`@primer/primitives` 11.10.1). In Midnight, secondary text and comments are lighter than
GitHub's `#959da5` and `#6a737d`, bad has the colour of its errors in code, and the changed part of an added line is fainter,
so that all can be read well enough. The left side is as the window in both, where GitHub's is `#1f2428` and `#f6f8fa`.

- The accent is the logo's fuchsia, not GitHub's blue: the main button has its darker colour (`#c026d3`, [brand/mark.svg](brand/mark.svg)), and links have its lighter one in Midnight, which can be read on the dark, and a darker one in Daylight. GitHub's main button is green, but green means that something went well in Agentur.
- The window has one plain colour in Mica's place, with no wallpaper and no veil. The pages show it through their
  holes, as they do a picture.
- WinUI's controls and the pages take their colours from the same table, so that the two cannot differ.
- All text has a contrast of at least 4.5 to 1 on the window, the left side and cards. On the changed part of a line in a
  diff, the weakest pairs have 3.5 to 1. A test checks both.
- WinUI does not let go of one brush: that of ordinary text, in the one of light and dark that Windows had when Agentur
  started. There the text of the controls keeps WinUI's own black or white, which is close to the table's.
- The panel by the tray icon takes light or dark and the accent, as with other themes, and keeps its acrylic.
- A contrast theme that is on in Windows comes before these too.
- **The names do not mention GitHub**, in the app or in the Store listing. Its licence covers the colours, not the
  trademark, and Agentur shows Copilot chats, so it could be taken for GitHub's own app. The source is named
  only in the third-party notices (§14).

**Keyboard and accessibility.** Ctrl+N new, Ctrl+F search, Ctrl+1 to 4 between
chats, Ctrl+W takes a chat off the board, Esc stops the agent, Shift+Tab next permission mode, F6 between panes. Up in an empty message box brings back the last message sent
in that conversation, and again the one before; Down goes forward, and past the last leaves the box empty. Once the words
are changed, the arrows move in them as usual. Permission
buttons have no single-key shortcut, so typing can never allow something. Light,
dark and high contrast. Narrator is told when a turn ends or a request arrives,
not every piece of text. Each control has a name that also says which project or agent it is for, and page and
group titles are headings. The chat follows Windows' text size when it is opened. It uses WinUI's colours, except that
the faintest text is darker in light mode, for a contrast of at least 4.5 to 1.

**Debug switches** as in Kabelpost: `--show`, `--pin`, `--settings`, `--theme=`,
`--lang=`, `--background`, `--probe-panel=folder`, and
`--simulate-conversations=N`, which uses the fake agent and made-up projects.

## 9. Taskbar panel and notifications

The panel is Kabelpost's: the host's own window, drawn with Direct2D, opening at
once from the tray icon.

```
┌──────────────────────────────────────────┐
│ Agents                             ⚙  ↗  │
│ ──────────────────────────────────────── │
│ ● Update the listing         Shapeword   │
│   Wants to run: git push origin main     │
│   [Allow once]  [Deny]                   │
│ ◌ Fix the tray badge         Kabelpost   │
│   Editing Host.cpp · 2 min               │
│ ✓ Calendar colours           Kabelpost   │
│   Done 09:12                             │
└──────────────────────────────────────────┘
```

- Conversations that need the user come first, then working ones, then those with
  background work, then those finished since the user last looked, eight at most.
- A click on a row opens the conversation, so **Open** is a button only where **Allow once** is missing.
- A button pressed within 0.6 s of the rows moving does nothing, so that a click meant for one request
  never answers another.
- **Allow once** is offered only when the panel shows the whole request. A command
  that does not fit, a file change or a question has **Open** instead. So does a request
  Claude Code marks as needing the user's full attention (`requires_user_interaction`).
  "Always" is never offered here.
- **Badge:** a dot on the tray icon while something waits for the user.
- **Notifications** are on for "needs you" and off for "done", since an agent
  waiting unseen is wasted time. They are not shown for a conversation in the window
  that is in front. One goes away when its request is answered anywhere, or the conversation is
  looked at. They have **Open** and **Deny**, never Allow. A turn the agent started itself follows the same rules, and a background task that finishes has no notification of its own.

## 10. Permissions

The agents' own permission systems decide what needs asking. Agentur shows the
request and returns the answer. It never answers on the user's behalf.

**The mode** says how much the agent asks. A button in the message box, with the mode's own icon, shows it
always, and opens a menu headed "Mode · Shift+Tab to switch". Each row has an icon, a name and one line about it, and the
chosen one has a check mark:

| Mode | What it says | Claude Code | Copilot |
|---|---|---|---|
| Manual | Asks before edits and most commands | `manual` | Agent, `allow_all` off |
| Accept edits | Edits and deletes project files without asking | `acceptEdits` | not offered |
| Plan | Explores and presents a plan before editing | `plan` | Plan |
| Auto | Runs what it judges lower-risk, blocks the rest, rarely asks | `auto`, if the model has it | `allow_all` auto, if offered |
| Bypass permissions | Runs even dangerous commands, almost never asks | `bypassPermissions` | `allow_all` on |

- The list comes from the agent. Those that Claude Code always has are there before it runs; Auto comes when it has said that
  the model has it, and is remembered. A mode of its own that somebody else chose is shown by its own name.
- While the message box is written in, its edge has the accent: one line, no glow round it. In Auto and Bypass it is red, as in Claude Code's
  extension for VS Code, and so is the send button.
- A line stands between the text and what is under it, which is laid out as in that extension too: **+** for files, the clock and the
  model to the left; the context ring, the mode and the send button to the right. Under 600 px the mode has only its icon.
- **Shift+Tab** in the message box goes to the next one, but never to Bypass, which has to be picked in the menu. Narrator
  says the new one. F6 is the way out of the box backwards.
- A new conversation begins in Manual. A resumed one keeps its mode, except Bypass: that ends when Agentur is closed, not
  when the agent's program ends because it was idle.
- **In Settings**, under each agent, the user can choose otherwise: **Permission mode for new conversations** (Manual, or the
  agent's default when it has no Manual, is as above) and **Permission mode when continuing** (As it was left, as above, or a
  mode). "Continuing" is whenever the agent's program is started again for a conversation that has been written in: after Agentur
  was closed, or after the program ended because it was idle. Bypass may be chosen for either; then it does not end with Agentur.
  The lists are the modes the agent last told of, so Copilot has none there before it has run. A change applies at once to the
  new conversation that is not yet written in, and otherwise from the next start.
- The change is sent at once, also while the agent works. A request already on show still waits for its answer, except
  in Bypass: going there allows every tool waiting for permission, as if Allow had been pressed on each. Questions,
  plans and forms still wait, since only the user can answer them.
- The button shows what the agent says it uses. If it refuses a mode, the button goes back.
- Claude Code can go to Bypass only when it was started with `--allow-dangerously-skip-permissions`, so it always is. That
  allows nothing by itself.
- Claude Code asks before a few commands in Bypass too, such as an `rm` of which it cannot tell what it would remove. Agentur
  shows these requests as any other, and does not answer them itself.
- The button is not there while another program runs the conversation: that one's mode is not known.
- Approving a plan with "accept edits" also changes the mode, and the button shows it.
- Effort stays in the button for the model, so it is not repeated here.

- A request shows what will happen in full: the whole command and its folder, the
  diff, or the address. Long ones scroll. They are never cut without saying so.
- **Always in this project** is offered only when the agent offers it, and is
  stored by the agent in its own settings. The text says exactly what is allowed.
- **Deny** can carry a message telling the agent what to do instead.
- Requests do not time out. They wait until answered, here or over Remote Control, or
  until the turn is stopped.
- Every answer is kept in `permission_log`. **Permission history**, a link in Settings, shows the latest 300 by day: what it
  was, whether it was allowed, and when. Opened, a line shows all of what was asked, as the card had it, and leads to the
  conversation. Answers to questions and forms allow nothing, and are not in it.

**Trusting a folder.** A project's files can carry settings that run commands, such
as hooks and MCP servers. Claude Code does not show its own trust question when
run this way, so Agentur asks before the first agent starts in a folder: "Do you
trust the files in this folder?" No agent is started without a yes.

## 11. Git

The agents do the Git work: committing, pushing, branching, merging, undoing. The user asks
in the chat, "commit this and push", and the agent runs git under the permissions in §10.
Agentur shows the result. The only buttons that change the repository are **Commit** and **Sync** in the Git
view (Sync also on a project on the left, §8), which an agent does without a conversation, and worktrees, below.

**The Git view** opens beside the chat from **Changes** in the menu of a conversation or project, or the number of files on the left.

```
┌──────────────────────────────────────────────────────────────────────────┐
│ Changes                                                                ✕ │
│ main · 2 commits to push                                                 │
│                                                                          │
│ Not committed                       │ Commits                            │
│ (Commit)  (Sync)                    │ Fix the tray badge     1 file · 2h │
│ ┌─────────────────────────────────┐ │ Count tokens by model  4 files · 1d│
│ │ Show what changed   git status  │ │ …                                  │
│ │ Committed "Fix the tray badge" ✕│ │                                    │
│ └─────────────────────────────────┘ │                                    │
│ ☑ 3 files changed          +46 −12  │                                    │
│ ☑ M Host.cpp        src/Kab…  +4 −1 │                                    │
│ ☐ M PanelWindow.cpp src/Kab… +30 −11│                                    │
│ ☑ N BadgeTests.cpp  tests     +12   │                                    │
└──────────────────────────────────────────────────────────────────────────┘
```

- It follows the active chat. In a window too narrow for both (under 800 px beside the left side) it lies
  over the chat. Opened from another project on the left it is headed "Changes in Kabelpost".
- **Two lists**, with no tabs: **Not committed** on the left and **Commits** on the right, a line between them.
  Each scrolls by itself, under its heading. Under 520 px wide they are one above the other.
  The line between them is dragged (or moved with the arrow keys) to give one more room; a double click
  makes them even again. How they share the room is kept.
- **The heading** has the branch, and how many commits there are to push or pull. Agentur never
  contacts the server, so this is as of the last fetch, and the tooltip says so.
- **Not committed** is everything git sees as changed in the folder, whoever changed it: the
  agent's edits, what its commands did, and the user's own work. It has the number of files and
  lines, then each file with its state (new, modified, deleted, renamed, or **!** for in conflict) and lines.
  Files already staged are marked. New files are counted one by one; ignored files are left out.
- **Commit and Sync** are above the list in **Not committed**, and what the agent says below them; those stay in
  place while the files scroll. Sync shows the commits it would push and pull, as of the last fetch: "Sync 3↑ 1↓",
  with nothing after it when there are none. Its tooltip and Narrator say it in words.
- **Each file has a box**, ticked: a file unticked is left out of Commit, and the agent is told to leave it as it is
  and unstage it if it is staged. The box on the line with the number ticks or unticks all. Commit is off when
  nothing is ticked. What is unticked is kept while the view is open on that project, and is not stored.
- **Commit and Sync** each start Claude Code in the project's folder with
  a task: Commit commits everything that is ticked, with a message in the style of the latest commits and the project's own rules,
  and does not push; Sync fetches, pulls (rebasing if git asks how), and pushes, setting an upstream on origin if
  there is none. On a conflict it aborts, so that all is as it was, and names the files.
  - It keeps no conversation (`--no-session-persistence`), is told that nobody can answer, and may run git and
    read files and nothing else (`--permission-mode dontAsk --allowedTools "Bash(git:*),Read,Grep,Glob"`), with
    the model and effort in **Settings**, under Claude, **Model for Commit and Sync** (Sonnet at low effort when
    nothing is chosen there, whatever the user's own default is; Claude Code does not list Sonnet, so Agentur adds it,
    with the levels of the others; another model keeps the effort if it has it): all else
    is refused without asking. It is told never to force, skip hooks or discard changes. None of the user's MCP
    servers are started.
  - What it says, and each command with what it is for, is shown below the buttons while it works, in the language
    of Agentur. That stays until it is closed with its cross or the next one begins, in the UI process only: it is
    never stored, and is gone when the window closes. One that went well also goes by itself once the files that are
    not committed change after it (as git read them after it was over, lines counted), since what it said is then
    about what was there before. One that failed or did not begin stays until it is closed. The host runs it, so it goes on without the window.
  - One at a time per project; the buttons are off meanwhile, and Commit when nothing has changed. It is ended after
    ten minutes. It needs Claude Code, also in a project whose conversations are Copilot's: only it can be told to
    refuse all else without asking.
  - Git is read again when it says something, so the list follows at once.
- **Commits** lists the latest 50 on the branch, with title, time and number of files. The ones not
  pushed are marked.
- **Branches.** With more than one branch here, the heading of Commits has a list of them: the one checked
  out first, then the others, the latest first, each with the commits it would bring if merged ("3 commits to
  merge", from `%(ahead-behind:HEAD)`; without the number before git 2.41) and **Worktree** when it is checked out in
  one. Chosen, another branch shows the commits it has that this one has not, opened as the others, or "Everything
  on agentur/fix is here already." That is how the user sees what an agent did in its worktree before asking for
  a merge. It only reads: nothing is checked out, and merging is asked of the agent. The choice is kept while the
  view is open on that folder, and goes back to the branch checked out when the branch is gone. The branches are
  read with `git for-each-ref` (at most 200) when the commits are and every ten seconds, since an agent in a
  worktree commits there without anything here changing.
- **A file** opens to its diff, drawn as in the chat. A click on its name, also in a commit, opens all of it over the chat,
  with **+** and **−** before the lines added and removed, and the first change in view. It has a cross;
  Esc closes it too, and so does choosing a conversation. A deleted file opens as it was. A file whose diff is over 2 MB or 20,000
  lines shows only the lines around the changes, and a long new file its beginning. Without git there are only the edits the
  agent reported, and not the rest of the file. Pictures and other binary files show their size before and after.
- **When a commit appears** while an agent works, the chat gets a notice: "New commit: Fix the tray
  badge · 1 file". It comes from the repository, not from reading the agent's commands, so it does
  not claim who made it. It is noticed only while the window is open; the Commits list has them all.
- **Without git**, or in a folder not under git, there is one list: it shows what the conversation has
  changed, as the agent reported its edits. Files changed by a command it ran are not included, and the page says so.

**How it is read**

- The UI process runs git, so nothing runs while the window is closed. It uses
  `git status --porcelain=v2 --branch --untracked-files=all -z`, `git diff --numstat -z`,
  `git diff` and `git log`, and no command that writes.
- `GIT_OPTIONAL_LOCKS=0` keeps it from taking the lock an agent's own git needs.
- It is read when the project is first shown, after each of the agent's tool calls, at the end of a turn, when
  the window is activated, and every ten seconds while the view is open. Nothing watches the folders: a
  build changes thousands of files, and nobody is looking most of the time.
- Between two reads there are at least two seconds, and five times as long as the last one took, so git
  never takes more than a sixth of the time. Opening the view and **Refresh** do not wait for that. One git at a time keeps all projects up to date, and
  another does what the user asks for, such as opening a file.
- Projects on the left get only the number of files. Lines are counted only for the open view.
- **It can be slow.** In 24 repositories on the developer's PC, with a build running, status took
  0.2 to 8.4 s and line counts 0.3 to 22 s. The number of files is therefore shown first and line
  counts are filled in after. The previous figures stay, marked as updating. A project where it takes
  over five seconds is read only at the end of a turn and on **Refresh**, a button only such projects have.
- Lists over 1,000 files show the first 1,000 and the full number of files, but no sum of lines, which would
  be of those shown only. In a test with 3,000 changed files the number came after 1.2 s and the lines after 3.9 s.
- **Safety.** A repository's settings can make git start programs. Git therefore runs only in
  folders the user trusts (§10), with `core.fsmonitor` off, `--no-ext-diff` and `--no-textconv`.
  Filters such as Git LFS still run.

**Worktrees.** In a git project, a new conversation can have a working copy of its
own: **New conversation in a worktree…** in the project's menu. The dialog asks for a name, and
suggests one from what is written in the message box. Creating and removing one is the only Git work Agentur does itself,
and only when the user chooses it: the copy must exist before there is an agent to ask.

- Agentur runs `git worktree add`, so it works the same for every agent. The
  copy goes in `%USERPROFILE%\.agentur\worktrees\<project>\<name>`, on a new branch
  `agentur/<name>` from the current commit. If the name is taken it gets a number. The commit is kept in
  the store.
- **On a branch that is there.** Once the branches are read, the dialog has **Branch**: "A new branch from the
  latest commit", then the branches here that are checked out nowhere (git allows a branch in one folder only), and
  those only on a server, such as a pull request's. That is for going on with what an agent did in a worktree that
  was removed, or with someone else's branch. Chosen, it names the folder, unless the user has written a name. One
  on a server gets a branch here of the same name that follows it (`--track`). The store marks whether the branch
  is Agentur's own: one that was there before is never deleted with an unused copy, only when the user ticks it
  on removing.
- The conversation is listed under its project, with the label **Worktree**. A new one started from it
  begins in the project.
- Uncommitted work and ignored files, such as `.env` and `node_modules`, are not in
  the copy. The dialog says so.
- Agentur does not suggest a worktree when another agent works in the folder: the agents are told of each other
  instead (§5, Several in one folder).
- **Finishing:** the conversation's menu on the left has Copy branch name and Remove worktree. Merging
  is done by asking the agent.
- **Removing** checks first. The dialog lists uncommitted files and commits on no other branch, and says that
  ignored files go too. The branch is kept unless the user chooses otherwise. The conversation stays, to read.
- It is refused while an agent works there, when something has changed since the list was shown, and when a
  program has something in it open. The last is found out by renaming the folder and back, before anything
  is deleted, since git would otherwise stop halfway.
- One that nothing was ever said or changed in is removed again, with its branch, when its empty
  conversation ends or the next time Agentur starts.

## 12. Setup and sign-in

**Finding the tools.** The host looks in `PATH` as the registry has it now (not as it
was when the host started), then in each tool's usual install folders. A file counts
only if `--version` answers with a version: VS Code puts a `copilot` stand-in on
`PATH` that only says Copilot CLI is missing. A path can be set by hand.

**Installing.** If a tool is missing, Settings → Agents says so and has **Install**, which runs the command below in a
visible terminal after a click. An empty chat with that agent has **Set up…**, which leads there.

Any one agent is enough. While none is on the PC, an empty chat is **Choose an agent to start**: the three alike, each with whose it is, what
account it needs, **Install** and **It is installed somewhere else…**, and a line for work PCs, where only some may be allowed. Agentur cannot tell
beforehand what is blocked, so it does not try to. After **Install** it looks for the agent every three seconds for a quarter of an hour, and when it is
there the chat takes the page's place, with a bar to sign in if that is needed. The quick window and the box under a terminal have
no room for the page, and lead to Settings. A new conversation, and an empty chat, gets the agent last used, or one that is
installed when that is not; one the user picks in the chat's menu stays, with **Set up…**.


| Agent | Command | Notes |
| --- | --- | --- |
| Claude | `winget install Anthropic.ClaudeCode` | Git for Windows is recommended, not required |
| Copilot | `winget install GitHub.Copilot` | The npm package needs Node.js 22 or later |
| OpenCode | `winget install Anomaly.OpenCode` | Also found where `npm install -g @opencode/cli` puts it. Free models need no sign-in |

Agentur does not bundle or change any of the tools, and installs none without a click.

**Updating.** Claude Code updates itself only in a terminal, so Agentur keeps it current: `claude update`, or `winget upgrade`
if winget installed it, at most every 12 hours and not on a metered connection. Settings → About can turn it off. It is not
done when `DISABLE_AUTOUPDATER` or `DISABLE_UPDATES` is set in Windows, in the user's Claude Code settings or in any an
organisation has made: from the admin console, in the registry (Group Policy, Intune) or in `managed-settings.json`. The other
tools' versions are the user's to choose.

**Signing in.** Each tool signs in by itself. **Sign in** opens it in a terminal, where
the user completes the tool's own steps. Agentur never shows a sign-in page and never
reads, stores or passes on the tools' tokens. Whether Claude is signed in comes from
`claude auth status`. Copilot CLI has no such command: it is signed in when it says how much of the plan is
used (§8). Until then it is not known, Settings says neither, and **Sign in** is there.

**API key for Claude.** The user can give an Anthropic API key instead. It is kept in
Credential Manager and passed to Claude Code as `ANTHROPIC_API_KEY`. Claude Code then
uses it ahead of a subscription, so Settings says "Billed to your API key" while it is
set. If the variable is already set in Windows, that is shown too.

**The agents' terms**, as read on 2026-12-25:

- Anthropic does not let third-party apps offer claude.ai login or handle its
  credentials. It does let each user sign in to the *unmodified* Claude Code with their
  own subscription or key, and forbids disabling any of its sign-in methods
  ([legal and compliance](https://code.claude.com/docs/en/legal-and-compliance)). The
  design above is made to fit this. The page does not name the case of a separate app
  starting the user's own copy, so **Anthropic is asked before release**.
- "Claude Code" and Anthropic's logos may not be part of a product or feature name. The
  UI says **Claude Agent** and uses neutral icons. The Store text may say, in plain
  words, that Agentur runs Claude Code.
- GitHub's documentation describes third-party use through its SDK and ACP, billed to
  each user's own subscription. ACP is in public preview, and "IDE integrations" are among
  its named uses. GitHub's brand rules forbid using its names or logos in a way that suggests affiliation, or as part of a
  product's own identity. Agentur names GitHub Copilot in plain text only, and uses no logos. Read on 2026-12-26.

## 13. Security and privacy

- **What agents can do.** They run as the user, with the user's rights, as they do in a
  terminal. Agentur adds no sandbox and says so at first start.
- **Agent output is untrusted.** A web page or file an agent has read can shape what it
  writes. The chat page therefore has a strict Content-Security-Policy, runs only
  Agentur's own script, and has HTML in Markdown switched off. It loads nothing from the
  internet: pictures by address are shown as links. Control characters and text-direction
  overrides are made visible in commands and file names.
- **Cards** are built only from the protocol's own requests, never from text, so an answer cannot
  imitate one. The page sends back a choice and the request's id, and the host checks that the request
  is still open. Previews are asked for as Markdown, not HTML.
- **Links** show their real target and open in the browser on a click. Only `https`,
  `http` and `mailto` do. File links open over the page or in the editor and never run a file.
- **Starting programs.** Arguments are passed as a list to a full path, never through a
  shell. The npm version's `.cmd` file is followed to the script it starts.
- **Link messages** are accepted only from Agentur's own executable, since they can allow
  a command.
- **Secrets.** Only the optional API key, in Credential Manager. Logs hold no message
  text, commands or file contents.
- **Privacy.** No telemetry and no account with the developer. Agentur itself makes no
  network connections. The agents connect to their own services under their own terms, and
  their telemetry is their own. The privacy page says both, and that Remote Control, when
  turned on, keeps the conversation on Anthropic's servers while connected.
- Conversations are kept unencrypted in the user's profile, as the tools' own transcripts
  are, and so is what the terminals wrote, which can hold secrets. Settings can delete Agentur's copy, and a terminal's is deleted with it.
- **Terminals and the model.** What a terminal writes reaches an agent only when the user or the agent asks for it: Fix with
  AI, or the agent's `terminal_output` tool. Its latest commands (not their output) are in `terminals.json` for the agents of
  that project. It can hold secrets; the tooltip of Fix with AI says that it is sent.
  The box reads the shell's history file for its suggestions; it stays on the PC, and no agent is given it.

## 14. Packaging and distribution

As in Kabelpost, published as nagel.se:

- **Microsoft Store (MSIX)** with `runFullTrust` and `startupTask`, and through it
  `winget`.
- **Per-user installer** (Inno Setup, no admin), x64 and ARM64, plus zips. It installs
  WebView2 if it is missing.
- Code signing through SignPath, if it accepts Agentur as well.
- Website, privacy statement and support at a page of its own under nagel.se.
- Open source under the MIT licence, as Kabelpost.
- **Third-party notices** open from About in Settings, in a dialog of their own, and come with every package: the licences of what is in
  `third_party/`. For Midnight and Daylight they have the MIT licences of GitHub's theme for VS Code (Copyright (c) 2020 Primer)
  and of Primer (Copyright (c) 2018 GitHub Inc.), and the line
  "Colors based on GitHub Theme for VS Code and Primer, by GitHub. Not affiliated with or endorsed by GitHub."

**Agents started from the Store version.** Programs started by a packaged app normally
run inside its package, where Windows can redirect what they write under `AppData`. An
agent installing something would then put it where no other program sees it. The host
starts agents outside the package
(`PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY`, breakaway for the process tree). On Windows
11 this holds for a child and its own child (§16).

**Store requirements.** The listing must say that Agentur needs Claude Code or Copilot
CLI and an account with one of them. Kabelpost's reading of the policies (11.16)
applies: generative AI is disclosed, and every answer has **Report this answer** in its right-click menu. It opens an email
to the developer for the user to read and send.

**The name.** A web search on 2026-12-25 found no app called Agentur. It is an ordinary
word in Swedish and German, so it may be hard to protect or already used by a company.
It is reserved in Partner Center, and trademarks are checked, in M0.

## 15. Milestones

Each milestone ends with a working, testable app.

| # | Milestone | Done when |
| --- | --- | --- |
| **M0** | Skeleton and spikes | Solution, `build.ps1`, Core and tests, host/UI split with `Link`, tray icon, empty window with navigation and search. The risks in §16 are answered, the name reserved, and Anthropic asked. |
| **M1** | One chat with Claude | Start, stream, stop, Markdown, tool calls with their summary line, failed commands opening by themselves and the setting that shows them all, diffs, and the permission, question, plan, tasks and background task cards. The model and effort picker. The process stays up for background work, and turns the agent starts itself are shown. The test for technical text passes. The fake agent plays recordings of all of it in tests. |
| **M2** | Conversations | Store, projects on the left with states, rows and labels, resuming, finding existing Claude conversations, drafts, renaming, search, the context gauge and the cache expiry line. |
| **M3** | Copilot | ACP client, capabilities, the form card for both agents, Copilot through the same UI with no special cases outside `Agents/`. The test for technical text passes with the Copilot recordings from M0. |
| **M4** | Side by side | Up to four chats, queue and limit, messages waiting their turn, `/` and `@`, attachments. Resource use: CPU and memory first, then GPU. Limits for all agents and per project. |
| **M5** | Taskbar and phone | Panel with Allow once and Deny, badge, notifications, the quick window and its shortcut, start with Windows, asking before quitting. Remote Control, with requests answered on the phone closing in Agentur. |
| **M6** | Git | The Git view with files, counts, diffs and commits, the count on the left, commit notices, opening in the editor. Creating and safely removing worktrees. |
| **M6b** | Tasks | The tasks of each project, read from Backlog.md's files, opening a task, and starting a conversation from one. Tests read files written by the real Backlog.md. |
| **M6c** | Agent count | The number of running sub-agents in the message box, with its list and **Stop** (§8), for both agents. Tests with recordings cover one and several, in the foreground and background, and a background command that is not counted. Copilot is tested offline only. |
| **M7** | Ship | Setup pages for both agents, 19 languages, accessibility pass, Store listing, installer, website and privacy page, answers on the agents' terms. |

**Status, 2026-12-26.** M0 is done except for what needs others: Copilot CLI installed and signed in, the
name reserved, and Anthropic asked. M1 to M6 are done. M7 is built, but nothing is published.
M6c is planned and not begun. Limits of what is done:

- Midnight and Daylight have been looked at in pictures, and switched between while the window was open. Not looked at with them: the panel
  by the tray icon, the quick window, a contrast theme and ARM64. The link to the third-party notices has not been clicked.
- The tasks (M6b) are tested with files that Backlog.md 2.0.6 wrote for an invented project.
- Resuming, copying and the cache line have been tried with recordings and invented conversations, not
  yet in a new conversation with the real Claude Code. The menus, dragging and Narrator have not been tried by hand.
- **Copilot has been run only offline, against a pretend model** (`COPILOT_OFFLINE`), with the real Copilot CLI
  1.0.129. Not seen yet: real models and their effort levels, being signed out, and tools that need the
  network, such as fetching a page.
- Continuing with another agent (§5) has been tried from Claude, up to the message box. No real Copilot has answered such a message.
- The form card has been tried with Copilot's questions and an MCP server through Copilot. For Claude it is checked
  by tests only.
- Real mouse dragging, dropping and pasting files, the menus and Narrator have not been tried by hand. What a drag
  does has been tried from code.
- In M4, Claude Code was the real program, but against a pretend model. `/` commands other than `/context` and `/compact` are
  only listed.
- The quick window (Release) comes 0.12 s after the shortcut the first time and 0.03 s after it later, within the goal of half
  a second (§8). The chat page behind it is ready 0.9 s after it was first shown. Pressed in the first 15 seconds after the host started, before a UI process waits, it
  still takes 0.6 to 1.2 s.
- **Remote Control has never been connected** (M5). Turning it on is tested with invented answers in the shape the VS Code
  extension expects, and with the real Claude Code without an account, which does not offer it. How messages from the
  phone arrive is a guess until it has been tried with one.
- In M5 a real notification, the tray icon's click, the question before quitting, starting with Windows and staying awake
  have not been tried by hand. The panel has been looked at in pictures, and the rules for notifications in tests and in a log.
- M6 has been tried with the real git and Claude Code in invented repositories, and a pretend model. Not tried:
  opening a file in the editor from the Git view, the new menu commands by hand, Git LFS, submodules, a
  worktree in a project of many gigabytes, and a worktree with Copilot.
- In M7 the rows in Settings were looked at in every state, but **Install** and **Sign in** were never clicked: they would have
  changed the developer's PC. The installer has been built, not run, and the Store packages have not been installed.
- Themes have not been tried in the installed Store package, nor with a Windows contrast theme on, nor chosen with the keyboard.
- The Store pictures are taken in English only. `tools\store-screenshots.py` takes the other 18 languages.
- The 17 languages beside English and Swedish were translated by AI, and no native speaker has read them.
- What Narrator is given has been read from code for the main window and Settings. Nobody has listened to it. High contrast has been
  tried for the chat page only.

## 16. Risks to prove early

Checked in M0, before building on them. Status as of 2026-12-25, on one Windows 11 PC with Claude
Code 2.1.337:

| # | Risk | Status |
| --- | --- | --- |
| 1 | **Claude Code's control messages may change.** They are typed in the Agent SDK but not documented. | **Mostly passed.** Worked in real conversations: allowing and denying a permission, a question answered in the user's own words, approving a plan and turning one down, the `response` field, changing model, mode and effort between turns, interrupting, stopping one background task and reading its output, and resuming after an idle end. Not tested: forms, and changing mode during a turn. Fallbacks for permissions and effort in §6. |
| 2 | **Copilot CLI's ACP server is in public preview**, and its documentation does not say whether it supports `session/load`, `session/list`, `configOptions`, `elicitation/create` or `authenticate`. | **Mostly passed**, with version 1.0.129 offline. It has all of them, and twelve recordings of it are tests. Left: a signed-in conversation with a real model. It can change with any version, so the recordings should be made again now and then. |
| 3 | **Agents started from an MSIX package** write to the real `AppData`, and so does everything they start. | **Passed on Windows 11.** With everything held in the package, files from a child and its child went to the package's private folder. Started the way Agentur starts agents, both went to the real `AppData` (`tools\probe-package.ps1`). Windows 10 is not tested. Fallback: the `unvirtualizedResources` capability, which needs Store approval. |
| 4 | **Anthropic's terms** for a public app that starts the user's own Claude Code. | **Open.** Ask in writing. If the answer is no, Claude is offered with an API key only, or left out of the Store version. |
| 5 | **Reading very large transcripts** from the end, while the CLI is writing to them. | **Mostly passed.** In M0, 161 files, the largest 1.1 GB. The first and last 64 KB gave folder, time and a title or first message for all of them, in 1.85 s; the goal was one second. So the stored list is shown at once and refreshed after. In M2, 168 files of 7.3 GB were listed in 1.7 s the first time, and the 14 largest opened in 15 to 266 ms; the goal is half a second. Following a file that grows passes with a test's own file, not yet with the CLI writing. |
| 6 | **Streaming over `WM_COPYDATA`** to four chats at once. | **Passed.** At 20 updates a second for each of four chats, all 2,400 messages arrived in order, half within 2 ms and the slowest after 26 ms. **Drawing passed.** In M4 four chats streamed text and code at once at 60 frames a second, for 8.6 s, with no frame over 17.1 ms (Debug). |
| 7 | **Memory** of several agent processes and WebView2 chats. | **Answered.** An idle Claude process uses 318 to 335 MB, so four use about 1.3 GB. Agentur's host uses 5 MB and its empty window under 80 MB (Debug). **Measured in M4** with four working conversations on show: Claude Code 347 to 363 MB each, Agentur's two processes 110 MB and the four chat pages 425 MB, so 2.0 GB in all. The limit of four and the 15 minutes stay. |
| 8 | **Remote Control in a conversation Agentur runs.** The request that turns it on is not published. | **Likely to work.** Anthropic's VS Code extension does it in the same JSON mode, and version 2.1.337 reports it as available there. Agentur's own request has not been tried, since it connects a conversation to the user's account. It is built (M5) and still not tried with an account. Test: turn it on, show the link, send a message and answer a request from a phone, and turn it off. Two fallbacks in §6. |
| 9 | **Background work and wakeups** (§3). | **Partly checked.** In a recorded conversation, Claude Code started a new turn by itself 0.1 s after a background command finished, and its `result` named the task as the reason. Not tested: scheduled wakeups in JSON mode and how to tell that one is pending, holding a wakeup back when four conversations work, and whether background tasks survive stopping a turn, since Claude Code exited after a stop (§6). |
| 10 | **Reading GPU use by process** cheaply (§8). | **Passed.** Through PDH, without administrator rights, the first reading took 0.45 to 1.3 s on a fully busy PC (Debug) and the ones after it under 0.1 s, on a thread of its own. Through WMI one reading had taken 4.6 s. |
| 11 | **Jobs within jobs** for limits (§3, §8). | **Passed, not packaged yet.** Agents run in all three levels, and CPU and memory limits can be set, changed and taken away while they work. A project's CPU limit is counted within the total: with 20 % for all, a project given 50 % got half of what it got without. Agentur converts it. Lower priority did make agents much slower on a busy PC, so only what they start has it (§8). To test: the same from the Store package, and Copilot. Without the outer jobs an agent still starts, but without limits, and the log says so. |
