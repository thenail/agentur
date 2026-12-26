// Records real conversations with Claude Code, for the tests and the fake
// agent to play back: tests\transcripts\claude\<scenario>.jsonl.
//
//   node tools\record-claude.mjs [scenario ...]
//
// Each line is {"out": ...}, something Claude Code said, or {"in": ...},
// something Agentur's side said, in the order they came. Uses the signed-in
// account, with small models, in a folder of its own under %TEMP%. The user's
// settings and MCP servers are left out.
//
// What says who recorded it is taken out before anything is written: the
// account, paths to the user's folder, signatures and the machine's own lists
// of commands and tools. Read a new recording before committing it anyway.
import { spawn } from 'node:child_process'
import { mkdirSync, writeFileSync, rmSync } from 'node:fs'
import { homedir, tmpdir } from 'node:os'
import { basename, join, dirname } from 'node:path'
import { fileURLToPath } from 'node:url'

const scenarios = {
  work: {
    files: {
      'src/badge.cpp': '#include "badge.h"\n\nvoid Update(Badge& badge, int newest, int lastSeen)\n{\n    badge.Set(true);\n}\n',
      'src/badge.h': '#pragma once\n\nstruct Badge\n{\n    bool on{ false };\n    void Set(bool value) { on = value; }\n};\n',
      'README.md': '# Demo\n\nA badge that stays on.\n',
    },
    say: ['Do this step by step, using exactly these tools. 1) Track the work with your task list tools (TaskCreate, then TaskUpdate), three tasks. 2) Glob for *.cpp and Grep for "badge". 3) Read src/badge.cpp. 4) Use Edit so the badge is only set when newest > lastSeen. 5) Run "git --version" with Bash. 6) Run "exit 3" with Bash; it will fail, that is expected. 7) Finish with a short summary that has a heading, a bullet list, a two-column table, and a cpp code block.'],
  },
  ask: {
    say: ['Use AskUserQuestion once to ask two questions together: which storage to use (Database or Files, give each option a short markdown preview), and which formats to support (JSON, CSV, XML; multiSelect true). Then repeat my answers in one sentence.'],
    ask: (questions) => Object.fromEntries(questions.map((q, i) => [q.question, i ? 'JSON, CSV' : 'A file per note, please'])),
  },
  plan: {
    mode: 'plan',
    say: ['Plan how to create a file a.txt with the letter a. Do not explore. Present a two-step plan with ExitPlanMode.'],
    plan: ['Call the file b.txt instead.', true],
  },
  background: {
    say: ['Start this in the background with Bash (run_in_background true): for i in 1 2 3 4 5 6; do echo tick $i; sleep 1; done . Then use the Agent tool once (general-purpose, not in the background) to answer: what is 2+2? The sub-agent should run "echo 4" with Bash. Then wait for the background command to end and report in one sentence.'],
  },
  stop: {
    say: ['Count from 1 to 400 in words, one per line, no code block.', 'Now say only: hello'],
    interruptAfter: 12,
  },
  tasks: {
    env: { CLAUDE_CODE_ENABLE_TODO_TOOLS: '1' },
    say: ['Use your task list tool to track three small tasks: "Read the notes", "Write the summary", "Check the spelling". Create them, then mark the first completed and the second in progress, then stop and say done.'],
  },
  denied: {
    say: ['Create hello.txt containing the word hi, with the Write tool.'],
    deny: ['Name it hello2.txt instead.'],
  },
}

const here = dirname(fileURLToPath(import.meta.url))
const target = join(here, '..', 'tests', 'transcripts', 'claude')

function clean(message, folder) {
  let m = structuredClone(message)
  const answer = m.type === 'control_response' && m.response?.response
  if (answer?.account) {
    m.response.response = {
      commands: (answer.commands ?? []).filter((c) => ['compact', 'review', 'init'].includes(c.name)),
      models: (answer.models ?? []).slice(0, 4),
      claude_code_version: answer.claude_code_version,
      current_permission_mode: answer.current_permission_mode,
      remote_control_available: answer.remote_control_available,
    }
  }
  if (m.type === 'system' && m.subtype === 'init')
    for (const key of ['tools', 'mcp_servers', 'slash_commands', 'terminal_slash_commands', 'skills', 'plugins', 'agents', 'memory_paths', 'apiKeySource'])
      delete m[key]
  const walk = (value, key) => {
    // Streamed in pieces, a path is split where nothing here would see it; the
    // whole input comes after, in the message itself.
    if (key === 'signature' || key === 'partial_json') return ''
    if (typeof value === 'string') {
      let text = value
      const swap = (from, to) => {
        for (const [a, b] of [[from, to], [from.replaceAll('\\', '/'), to.replaceAll('\\', '/')], [from.replaceAll('\\', '\\\\'), to.replaceAll('\\', '\\\\')],
          ['/' + from[0].toLowerCase() + from.slice(2).replaceAll('\\', '/'), '/' + to[0].toLowerCase() + to.slice(2).replaceAll('\\', '/')],
          [from.replace(/[^A-Za-z0-9]/g, '-'), to.replace(/[^A-Za-z0-9]/g, '-')]])
          text = text.replaceAll(a, b)
      }
      swap(folder, 'C:\\Dev\\Demo')
      swap(homedir(), 'C:\\Users\\me')
      return text
    }
    if (Array.isArray(value)) return value.map((v) => walk(v))
    if (value && typeof value === 'object') return Object.fromEntries(Object.entries(value).map(([k, v]) => [k, walk(v, k)]))
    return value
  }
  return walk(m)
}

function record(name) {
  const s = scenarios[name]
  const folder = join(tmpdir(), 'agentur-record', name)
  rmSync(folder, { recursive: true, force: true })
  mkdirSync(folder, { recursive: true })
  for (const [file, text] of Object.entries(s.files ?? {})) {
    mkdirSync(dirname(join(folder, file)), { recursive: true })
    writeFileSync(join(folder, file), text)
  }

  const claude = join(homedir(), '.local', 'bin', 'claude.exe')
  const p = spawn(claude, ['-p', '--input-format', 'stream-json', '--output-format', 'stream-json', '--verbose', '--include-partial-messages',
    '--permission-prompt-tool', 'stdio', '--permission-mode', s.mode ?? 'manual', '--model', 'haiku',
    '--no-session-persistence', '--strict-mcp-config', '--setting-sources', ''], { cwd: folder, windowsHide: true, env: { ...process.env, ...s.env } })

  const lines = []
  let requests = 0, turn = 0, deltas = 0, plans = 0, denials = 0, rest = ''
  const send = (m) => { lines.push({ in: m }); p.stdin.write(JSON.stringify(m) + '\n') }
  const request = (r) => send({ type: 'control_request', request_id: 'h' + ++requests, request: r })
  const say = () => send({ type: 'user', message: { role: 'user', content: s.say[turn] } })
  const answer = (id, response) => send({ type: 'control_response', response: { subtype: 'success', request_id: id, response } })

  return new Promise((done) => {
    const timer = setTimeout(() => { console.log(name, 'timed out'); p.kill() }, 150_000)
    p.stdout.on('data', (chunk) => {
      rest += chunk
      for (let end; (end = rest.indexOf('\n')) >= 0;) {
        const m = JSON.parse(rest.slice(0, end))
        rest = rest.slice(end + 1)
        lines.push({ out: m })
        if (m.type === 'control_response' && m.response.request_id === 'h1') say()
        else if (m.type === 'control_request' && m.request.subtype === 'can_use_tool') {
          const { tool_name: tool, input } = m.request
          if (tool === 'AskUserQuestion') answer(m.request_id, { behavior: 'allow', updatedInput: { ...input, answers: s.ask(input.questions) } })
          else if (tool === 'ExitPlanMode' && s.plan?.[plans] !== true) answer(m.request_id, { behavior: 'deny', message: s.plan[plans++] })
          else if (s.deny?.[denials]) answer(m.request_id, { behavior: 'deny', message: s.deny[denials++] })
          else answer(m.request_id, { behavior: 'allow', updatedInput: input })
        } else if (m.type === 'stream_event' && m.event.delta?.type === 'text_delta' && s.interruptAfter && ++deltas === s.interruptAfter) request({ subtype: 'interrupt' })
        else if (m.type === 'result') {
          if (++turn < s.say.length) say()
          else p.stdin.end()
        }
      }
    })
    p.on('exit', (code) => {
      clearTimeout(timer)
      const text = lines.map((l) => `{"${l.out ? 'out' : 'in'}":${JSON.stringify(clean(l.out ?? l.in, folder))}}\n`).join('')
      if (text.toLowerCase().includes(basename(homedir()).toLowerCase())) console.log(name, 'NOT WRITTEN: the user name is still in it')
      else writeFileSync(join(target, name + '.jsonl'), text)
      console.log(name, 'exit', code, lines.length, 'lines')
      done()
    })
    request({ subtype: 'initialize', perTaskStopAffordance: true })
  })
}

mkdirSync(target, { recursive: true })
const chosen = process.argv.slice(2)
await Promise.all((chosen.length ? chosen : Object.keys(scenarios)).map(record))
