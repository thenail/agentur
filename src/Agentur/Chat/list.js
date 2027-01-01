// Draws lines in groups, each of which opens (DESIGN.md section 8). What they
// are, and every word, comes from Core.
'use strict'

const main = document.getElementById('view')

let view = {}
const open = new Set() // the lines that are open, by key
const wide = new Set() // the features that are open, by key
let all = false // the long lists are shown whole
const parts = new Map() // key -> what is under the line, drawn

function chevron(key, label, isOpen, change) {
  return make('button', { 'aria-expanded': String(isOpen), 'aria-label': label, 'data-key': key, onclick: change }, make('span', { 'aria-hidden': 'true' }, '\uE76C'))
}

const signs = { start: '\uE768', hide: '\uED1A', show: '\uE7B3', delete: '\uE74D', done: '\uE73E', undo: '\uE7A7' }

/** All lines of a group, also those in features. */
const rowsOf = (group) => [...group.rows, ...(group.features ?? []).flatMap((f) => f.rows)]

/** The small buttons at the end of a line. */
const toolsOf = (row) => row.tools && make('span', { class: 'tools' }, ...row.tools.map((tool) =>
  make('button', { class: tool.sign, title: tool.text, 'aria-label': `${tool.text}, ${row.title}`, 'data-key': 'tool ' + tool.key, onclick: () => post('button', { key: tool.key }) }, signs[tool.sign])))

function rowOf(row, isOpen, change) {
  return make('div', { class: 'row' + (row.dim ? ' dim' : '') },
    row.dot && make('span', { class: `dot ${row.dot}`, title: row.dotText, 'aria-hidden': 'true' }),
    make('span', { class: 'title', title: [row.title, row.waits].filter(Boolean).join('\n') }, row.title),
    row.end && make('span', { class: 'end' }, row.end),
    // One that leads to another page has no arrow.
    row.goes ? make('button', { 'aria-label': row.title, 'data-key': row.key, onclick: change })
      : chevron(row.key, [row.dotText, row.title, row.end, row.waits].filter(Boolean).join(', '), isOpen, change),
    toolsOf(row))
}

function lineOf(row) {
  if (row.goes) return [rowOf(row, false, () => post('open', { key: row.key }))]
  const isOpen = open.has(row.key)
  const line = rowOf(row, isOpen, () => {
    if (open.delete(row.key)) parts.delete(row.key)
    else { open.add(row.key); post('open', { key: row.key }) }
    draw()
  })
  if (!isOpen) return [line]
  if (!parts.has(row.key)) parts.set(row.key, make('div', { class: 'under' }))
  return [line, parts.get(row.key)]
}

/** A feature, and when it is open the tasks that are left of it. */
function featureOf(feature) {
  const isOpen = wide.has(feature.key)
  const line = rowOf(feature, isOpen, () => {
    if (!wide.delete(feature.key)) wide.add(feature.key)
    draw()
  })
  return isOpen ? [line, make('div', { class: 'parts' }, ...feature.rows.flatMap(lineOf))] : [line]
}

/** All that is done: one line, and when it is open a group for each day. */
function doneOf(done) {
  const isOpen = wide.has(done.key)
  const line = rowOf(done, isOpen, () => {
    if (!wide.delete(done.key)) wide.add(done.key)
    draw()
  })
  line.classList.add('past')
  return isOpen ? [line, make('div', { class: 'parts' }, ...done.groups.flatMap(linesOf))] : [line]
}

function linesOf(group) {
  // Of what only leads on, the latest are enough to begin with.
  const some = !all && group.rows[0]?.goes && group.rows.length > 25
  const lines = (group.features ?? []).flatMap(featureOf).concat((some ? group.rows.slice(0, 20) : group.rows).flatMap(lineOf))
  if (some) lines.push(make('button', { class: 'button more', onclick: () => { all = true; draw() } }, say('PageShowAll')))
  if (group.name) lines.unshift(make('h2', {}, group.name))
  return lines
}

// ------------------------------------------------------- the token page

/** A line for each model and effort, over time, and filled below it. */
function graphOf(chart) {
  const { points, lines, scale, most } = chart, count = points.length
  const x = (i) => (i + .5) / count * 100
  const el = (name, attributes) => {
    const made = document.createElementNS('http://www.w3.org/2000/svg', name)
    for (const [key, value] of Object.entries(attributes)) made.setAttribute(key, value)
    return made
  }
  const svg = el('svg', { viewBox: '0 0 100 100', preserveAspectRatio: 'none', 'aria-hidden': 'true' })
  const over = lines.map((line, n) => {
    const way = points.map((p, i) => [x(i), 100 - p.values[n] / most * 100])
    // A single day is no line yet: it goes all the way across.
    return way.length > 1 ? way : [[0, way[0][1]], [100, way[0][1]]]
  })
  const put = (name, n, way) => svg.append(el(name, { class: 'c' + lines[n].colour, points: way.map((at) => at.join()).join(' ') }))
  // The highest is filled first, so that the lower ones are seen in it; of
  // the lines, the one used most is on top.
  const last = points.at(-1).values
  for (const n of lines.map((_, n) => n).sort((a, b) => last[b] - last[a])) put('polygon', n, [[over[n][0][0], 100], ...over[n], [over[n].at(-1)[0], 100]])
  for (let n = lines.length; n-- > 0;) put('polyline', n, over[n])
  const key = (line) => make('i', { class: 'key c' + line.colour })
  const tip = make('div', { class: 'readout', hidden: true })
  const columns = points.map((point, i) => {
    const used = lines.map((line, n) => ({ line, value: point.values[n], text: point.texts[n] })).filter((u) => u.value > 0).sort((a, b) => b.value - a.value)
    const column = make('span', { class: 'at', tabIndex: i === count - 1 ? 0 : -1, role: 'img', 'aria-label': `${point.label}: ${used.map((u) => `${u.line.name} ${u.text}`).join(', ') || 0}` },
      ...used.map((u) => {
        const dot = make('i', { class: 'dot c' + u.line.colour })
        dot.style.bottom = `${u.value / most * 100}%`
        return dot
      }))
    const show = () => {
      tip.replaceChildren(make('div', { class: 'when' }, point.label), ...(used.length ? used.map((u) => make('div', {}, key(u.line), make('b', {}, u.text), make('span', {}, u.line.name))) : [make('b', {}, '0')]))
      tip.hidden = false
      // Beside the day, on the side where there is room.
      const at = column.offsetLeft + column.offsetWidth / 2
      tip.style.left = `${at + 12 + tip.offsetWidth > column.parentNode.offsetWidth ? Math.max(0, at - 12 - tip.offsetWidth) : at + 12}px`
    }
    column.onmouseenter = column.onfocus = show
    column.onmouseleave = column.onblur = () => { tip.hidden = true }
    column.onkeydown = (e) => {
      const to = e.key === 'ArrowLeft' ? column.previousElementSibling : e.key === 'ArrowRight' ? column.nextElementSibling : null
      if (!to?.classList.contains('at')) return
      e.preventDefault()
      column.tabIndex = -1
      to.tabIndex = 0
      to.focus()
    }
    return column
  })
  const marks = scale.map((text, n) => {
    const mark = make('div', { class: 'mark', 'aria-hidden': 'true' }, make('span', {}, text))
    mark.style.bottom = `${n / (scale.length - 1) * 100}%`
    return mark
  })
  return make('section', { class: 'chart graph' }, make('div', { class: 'name' }, chart.name), make('div', { class: 'total' }, chart.total),
    make('div', { class: 'legend' }, ...lines.map((line) => make('span', {}, key(line), line.name, make('b', {}, line.text)))),
    make('div', { class: 'area', role: 'group', 'aria-label': chart.name }, ...marks, svg, ...columns, tip),
    make('div', { class: 'ends', 'aria-hidden': 'true' }, make('span', {}, points[0].label), count > 1 && make('span', {}, points.at(-1).label)))
}

/** What the project may use. Each is set as soon as it is changed. */
function limitsOf(limits) {
  const field = (f) => make('label', { class: 'limit' }, make('span', {}, f.text), make('input', {
    type: 'number', min: f.least, max: f.most, step: 1, placeholder: limits.none, value: f.value || '', 'data-key': f.key,
    onchange: (e) => {
      const number = Math.round(Number(e.target.value))
      const value = number > 0 ? Math.min(Math.max(number, f.least), f.most) : 0
      e.target.value = value || ''
      post('button', { key: f.key + value })
    },
    onkeydown: (e) => { if (e.key === 'Enter') e.target.blur() },
  }))
  return [make('h2', {}, limits.name), make('div', { class: 'limits' }, ...limits.fields.map(field),
    make('div', { class: 'why' }, limits.note),
    limits.full && make('label', { class: 'tick' }, make('input', { type: 'checkbox', checked: limits.fullOn, 'data-key': 'limit full ', onchange: (e) => post('button', { key: 'limit full ' + (e.target.checked ? 1 : 0) }) }), make('span', {}, limits.full)))]
}

/** The MCP servers an agent has in the project, each with a switch. */
function serversOf(section) {
  const row = (r) => make('label', { class: 'tick server' },
    // Not disabled while a change is made, which would take the focus away.
    make('input', { type: 'checkbox', role: 'switch', checked: r.on, 'aria-disabled': r.locked && 'true', 'data-key': r.key, onchange: (e) => {
      if (r.locked) e.target.checked = r.on
      else post('button', { key: r.keys[e.target.checked ? 1 : 0] })
    } }),
    make('span', { class: 'what' }, make('span', {}, r.name), r.about && make('span', { class: 'about' }, r.about)))
  return [make('h2', {}, section.name), make('div', { class: 'limits' }, ...section.rows.map(row),
    section.wait && make('div', { class: 'why', role: 'status' }, section.wait),
    section.refused && make('div', { class: 'why refused', role: 'alert' }, section.refused),
    make('div', { class: 'why' }, section.note))]
}

/** What the project's agents read: its instruction files, the user's own
 * words for it, and more folders. */
function readsOf(reads) {
  const file = (f) => make('div', { class: 'tick server' },
    make('span', { class: 'what' }, make('a', { tabIndex: 0, 'data-key': f.key, onclick: () => post('button', { key: f.key }) }, f.name),
      make('span', { class: 'about' }, f.about)))
  const folder = (f) => make('div', { class: 'row folder' },
    make('span', { class: 'what' }, make('span', { class: 'title', title: f.name }, f.name), f.about && make('span', { class: 'about' }, f.about)),
    make('span', { class: 'tools' }, make('button', { class: 'delete', title: reads.remove, 'aria-label': `${reads.remove}, ${f.name}`, 'data-key': f.key, onclick: () => post('button', { key: f.key }) }, signs.delete)))
  return [
    make('h2', {}, reads.filesName), make('div', { class: 'limits' }, ...reads.files.map(file),
      reads.filesNone && make('div', {}, reads.filesNone),
      make('div', { class: 'why' }, reads.filesNote)),
    make('h2', {}, reads.ownName), make('div', { class: 'limits' },
      make('textarea', { class: 'own', rows: 5, maxLength: reads.ownMost, placeholder: reads.ownHint, 'aria-label': reads.ownName, 'data-key': 'instructions', value: reads.own,
        // When it is left, as a number is.
        onchange: (e) => post('button', { key: 'instructions ' + e.target.value }) }),
      make('div', { class: 'why' }, reads.ownNote)),
    make('h2', {}, reads.foldersName), make('div', { class: 'limits' }, ...reads.folders.map(folder),
      reads.foldersNone && make('div', {}, reads.foldersNone),
      reads.add && make('div', {}, make('button', { class: 'button', 'data-key': 'folders add', onclick: () => post('button', { key: 'folders add' }) }, reads.add)),
      make('div', { class: 'why' }, reads.foldersNote)),
  ]
}

// ------------------------------------------------------------ terminals

/** The terminal on show (DESIGN.md section 8, "Terminals"): xterm.js draws
 * what its shell writes and sends back the keys. Kept between drawings, so
 * that what is selected in it stays; the host sends all that it has kept
 * when the page is made again. */
const shell = { id: '', term: null, fit: null, box: null, screen: null, pageAt: 0, opened: false, size: '' }

/** A colour as xterm.js reads it, whatever the page's CSS has. */
const paint = document.createElement('canvas').getContext('2d')
function resolved(colour, fallback) {
  paint.fillStyle = fallback
  if (colour) paint.fillStyle = colour
  return paint.fillStyle
}

/** A colour that may be see-through, as it shows on another. */
function opaque(colour, under) {
  paint.clearRect(0, 0, 1, 1)
  paint.fillStyle = under
  paint.fillRect(0, 0, 1, 1)
  paint.fillStyle = colour
  paint.fillRect(0, 0, 1, 1)
  const [r, g, b] = paint.getImageData(0, 0, 1, 1).data
  return '#' + [r, g, b].map((n) => n.toString(16).padStart(2, '0')).join('')
}

/** The page's own colours, and the 16 of a console as list.css has them. */
function themeOf() {
  const style = getComputedStyle(document.documentElement)
  const value = (name) => style.getPropertyValue(name).trim()
  const names = ['black', 'red', 'green', 'yellow', 'blue', 'magenta', 'cyan', 'white',
    'brightBlack', 'brightRed', 'brightGreen', 'brightYellow', 'brightBlue', 'brightMagenta', 'brightCyan', 'brightWhite']
  const accent = resolved(value('--accent'), '#005fb8')
  const ground = resolved(value('--ground'), '#fff')
  // What it writes is in the colour of a command's output in a conversation
  // (chat.css .box.output), as solid as it shows there on the page's ground.
  const text = opaque(resolved(value('--second'), '#444'), ground)
  const theme = {
    // The window's backdrop shows through, as it does behind the rest of the
    // page: the page's ground, but not drawn. xterm.js measures the contrast
    // (minimumContrastRatio) against its colour without the opacity.
    background: ground.startsWith('#') ? ground + '00' : '#00000000', foreground: text, cursor: text, cursorAccent: ground,
    selectionBackground: accent.startsWith('#') ? accent + '66' : accent,
  }
  names.forEach((name, i) => { theme[name] = opaque(resolved(value(`--a${i}`), '#888'), ground) })
  return theme
}

const zoomOf = () => parseFloat(getComputedStyle(document.documentElement).getPropertyValue('--zoom')) || 1

function copySelected(term) {
  if (!term.hasSelection()) return false
  navigator.clipboard.writeText(term.getSelection()).catch(() => {})
  term.clearSelection()
  return true
}

function makeTerminal(terminal) {
  shell.term?.dispose()
  shell.id = terminal.id
  shell.opened = false
  clearTimeout(shell.sizing)
  shell.size = ''
  shell.replays = 0
  shell.runs = false
  // xterm.js draws in the screen, out of the page's zoom (list.css).
  shell.screen = make('div', { class: 'screen' })
  shell.box = make('div', { class: 'term' }, shell.screen)
  const term = new Terminal({
    allowTransparency: true, cursorBlink: true, scrollback: 10000, fontFamily: '"Cascadia Mono", Consolas, monospace',
    fontSize: Math.round(13 * zoomOf()), lineHeight: 18 / 13, theme: themeOf(), windowsPty: { backend: 'conpty' },
    // As in VS Code: text that would hardly show on its colour, such as
    // PowerShell's folders (black on blue) or yellow on a light page, is
    // made lighter or darker until it reads.
    minimumContrastRatio: 4.5,
  })
  const fit = new FitAddon.FitAddon()
  term.loadAddon(fit)
  term.onData((data) => {
    // The prompt is the box under the terminal: what is typed goes there, but
    // not what xterm.js answers a program that asks.
    if (!promptHidden() || /^\x1b\[[?>\d;]*[cRnIO]$/.test(data)) return post('terminalInput', { data })
    post('terminalTyped', { data: data === '\r' || data.startsWith('\x1b') ? '' : data.replace(/\r/g, '\n').replace(/[\x00-\x09\x0b-\x1f\x7f]/g, '') })
  })
  // Where the prompt begins and ends, as the shell tells (Core::Terminal::Integration).
  shell.prompt = null
  term.parser.registerOscHandler(133, (data) => {
    const { baseY, cursorY, cursorX } = term.buffer.active
    // One that ends no command, such as after Ctrl+L, is drawn again from the
    // left, and the cursor may not have been moved there yet.
    if (data[0] === 'D') shell.again = data === 'D' ? shell.prompt ?? {} : null
    else if (data[0] === 'A') shell.prompt = { from: baseY + cursorY, column: shell.again ? 0 : cursorX }
    else if (data[0] === 'B' && shell.prompt) {
      Object.assign(shell.prompt, { height: shell.again?.height ?? Math.max(0, baseY + cursorY - shell.prompt.from), line: baseY + cursorY, end: cursorX, ready: true })
      if (!shell.replays && view.terminal?.box && document.hasFocus()) post('terminalIdle')
    } else if (data[0] === 'C') shell.prompt = null
    return true
  })
  term.onRender(hidePrompt)
  term.onScroll(hidePrompt)
  // onScroll tells of new lines, onRender of all else that moves the text.
  term.onScroll(syncPage)
  term.onRender(syncPage)
  // The wheel scrolls the page, as beside the terminal, and not xterm.js; but
  // it goes to a program that takes the mouse or the whole screen.
  shell.box.addEventListener('wheel', (e) => {
    if (term.buffer.active.type === 'normal' && term.modes.mouseTrackingMode === 'none') e.stopPropagation()
  }, { capture: true, passive: true })
  term.attachCustomKeyEventHandler((e) => {
    if (e.type !== 'keydown') return true
    const ctrl = e.ctrlKey && !e.altKey && !e.metaKey
    const key = e.key.toLowerCase()
    // Ctrl+C copies what is selected, as in Windows Terminal; without a
    // selection it goes to the shell, which stops what runs.
    if (ctrl && key === 'c' && copySelected(term)) { e.preventDefault(); return false }
    if (ctrl && e.shiftKey && key === 'c') { copySelected(term); e.preventDefault(); return false }
    // Ctrl+V pastes as the page pastes: xterm.js takes it from there.
    if (ctrl && key === 'v') return false
    // The window's own keys go to the window.
    if (e.key === 'F6' || (ctrl && !e.shiftKey && /^[nw1-4]$/.test(key)) || (ctrl && e.shiftKey && key === 'g')) return false
    return true
  })
  // A right click copies what is selected, or pastes, as in a console.
  shell.box.addEventListener('contextmenu', (e) => {
    e.preventDefault()
    if (copySelected(term)) return
    navigator.clipboard.readText().then((text) => { if (text) term.paste(text) }).catch(() => {})
  })
  shell.term = term
  shell.fit = fit
  shell.box.setAttribute('aria-label', terminal.label)
}

function sendSize(cols, rows) {
  clearTimeout(shell.sizing)
  const size = `${cols}x${rows}`
  if (size === shell.size) return
  const send = () => {
    shell.size = size
    post('terminalSize', { columns: cols, rows })
  }
  // The console draws all anew for each size: only for the one it stays at.
  if (shell.size) shell.sizing = setTimeout(send, 80)
  else send()
}

/** A row's height, in which the page's scrolling counts the lines. */
const rowHeight = () => shell.screen.clientHeight / shell.term.rows || 18

/** The page is as long as what the terminal keeps, and stands where the
 * terminal does, so that it scrolls, and shows its scrollbar, as a conversation. */
function syncPage() {
  const { term } = shell
  if (!view.terminal || !shell.opened || !shell.box.isConnected) return
  const { baseY, viewportY } = term.buffer.active
  const row = rowHeight()
  const height = `${(innerHeight + Math.round(baseY * row)) / zoomOf()}px`
  if (document.body.style.height !== height) document.body.style.height = height
  // Not moved within a row, against the hand that scrolls it.
  if (Math.round(scrollY / row) !== viewportY) scrollTo(0, viewportY * row)
  shell.pageAt = scrollY
}

/** The user has scrolled the page, unless it stands where syncPage left it. */
addEventListener('scroll', () => {
  if (!view.terminal || !shell.opened || Math.abs(scrollY - shell.pageAt) < 1) return
  shell.pageAt = scrollY
  const line = Math.round(scrollY / rowHeight())
  shell.term.scrollToLine(line)
  // After a change of the text size xterm.js goes wrong the first time: it
  // still counts in the old rows' height.
  if (shell.term.buffer.active.viewportY !== line) shell.term.scrollToLine(line)
})

/** The shell waits, and the box under the terminal stands for its prompt. */
const promptHidden = () => !!(view.terminal?.box && shell.prompt?.ready && !shell.prompt.shown && shell.term.buffer.active.type === 'normal')

/** Takes the prompt out of sight while it waits: it is the last there is, so
 * all from it on. It shows again when something else stands in it, such as a
 * command that is not whole, which the shell asks to go on. */
function hidePrompt() {
  const { term, prompt } = shell
  const rows = [...term?.element?.querySelector('.xterm-rows')?.children ?? []]
  if (!promptHidden()) {
    for (const row of rows) row.style.visibility = row.style.clipPath = ''
    return
  }
  const { baseY, cursorY, cursorX, viewportY } = term.buffer.active
  if (cursorX === prompt.end) {
    prompt.line = baseY + cursorY
    clearTimeout(prompt.waits)
    prompt.waits = 0
  } else if (!prompt.waits) {
    prompt.waits = setTimeout(() => {
      prompt.waits = 0
      if (shell.prompt !== prompt || shell.term.buffer.active.cursorX === prompt.end) return
      prompt.shown = true
      hidePrompt()
    }, 600)
  }
  const first = prompt.line - prompt.height - viewportY
  rows.forEach((row, i) => {
    // After output that did not end its line, it is on the same row.
    const shares = i === first && prompt.column > 0
    row.style.visibility = i < first || shares ? '' : 'hidden'
    row.style.clipPath = shares ? `inset(0 ${100 - 100 * prompt.column / term.cols}% 0 0)` : ''
  })
}
// What runs gets the keys when the window gives the page the focus.
addEventListener('focus', () => { if (view.terminal && shell.opened && !promptHidden()) shell.term.focus() })

/** As high as the window leaves it, above the space at the page's end. */
function fitTerminal() {
  const screen = shell.screen
  if (!screen?.isConnected || !shell.opened) return
  screen.style.height = `${Math.max(120, innerHeight - screen.getBoundingClientRect().top - Math.round(24 * zoomOf()))}px`
  const size = shell.fit.proposeDimensions()
  if (size?.cols && size.rows) {
    // A console that runs is told, and the size comes back in its place in what
    // it writes (takeOutput): what it drew for another size may be on its way.
    if (!shell.runs) shell.term.resize(size.cols, size.rows)
    sendSize(size.cols, size.rows)
  }
  syncPage()
}
addEventListener('resize', () => requestAnimationFrame(fitTerminal))
matchMedia('(prefers-color-scheme: dark)').addEventListener('change', () => restyleTerminal())

function terminalOf(terminal) {
  if (shell.id !== terminal.id || !shell.term) makeTerminal(terminal)
  // A command that failed, above the screen: the agent below may fix it.
  const failed = terminal.failed && make('div', { class: 'failed', role: 'status' },
    make('span', { class: 'what' }, terminal.failed.text),
    make('button', { class: 'button', title: terminal.failed.note, 'data-key': terminal.failed.key, onclick: () => post('button', { key: terminal.failed.key }) }, terminal.failed.fix))
  return [terminal.note && make('div', { class: 'why' }, terminal.note), failed, shell.box].filter(Boolean)
}

/** After it is in the page: xterm.js measures what it draws in. */
function placeTerminal() {
  const first = !shell.opened
  if (first) {
    shell.term.open(shell.screen)
    shell.opened = true
  }
  fitTerminal()
  hidePrompt()
  if (first) shell.term.focus()
}

/** What the host sends of what it has written: with whole, all that it has
 * kept, for a terminal drawn anew, in pieces, each at the size that it was
 * written for (Core::Terminal::Kept). xterm.js writes later, so all of it goes
 * in its queue, also what is done between the pieces. past is what was written before its shell,
 * until the shell has written it itself (Terminals::Start): above the screen,
 * as the new console begins with an empty one. */
function takeOutput(data) {
  if (data.id !== shell.id || !shell.term) return
  const { term } = shell
  const then = (act) => term.write('', () => { if (shell.term === term) act() })
  const sized = ({ columns, rows }) => { if (columns && rows) term.resize(columns, rows) }
  const pieces = data.pieces ?? []
  const play = () => {
    for (const piece of pieces) {
      then(() => sized(piece))
      term.write(piece.text)
    }
  }
  if (!data.whole) return play()
  shell.replays++
  then(() => {
    term.reset()
    shell.prompt = null
    shell.runs = data.open
    if (pieces[0]) sized(pieces[0])
  })
  if (data.past) term.write(data.past + (data.open ? '\r\n'.repeat((pieces[0]?.rows || term.rows) - 1) : ''))
  play()
  then(() => {
    shell.replays--
    fitTerminal()
    hidePrompt()
  })
}

/** The theme or the text size has changed. */
function restyleTerminal() {
  if (!shell.term) return
  shell.term.options.theme = themeOf()
  shell.term.options.fontSize = Math.round(13 * zoomOf())
  fitTerminal()
}

function tableOf(table) {
  const cell = (tag, text, i, key) => make(tag, { class: i < table.words ? '' : 'number' }, key && i === 0 ? make('a', { tabIndex: 0, 'data-key': key, onclick: () => post('under', { key }) }, text) : text)
  return [make('h2', {}, table.name), make('div', { class: 'table' }, make('table', { class: 'figures' },
    make('thead', {}, make('tr', {}, ...table.head.map((h, i) => cell('th', h, i)))),
    make('tbody', {}, ...table.rows.map((row) => make('tr', {}, ...row.cells.map((c, i) => cell('td', c, i, row.key))))),
    table.sum && make('tfoot', {}, make('tr', {}, ...table.sum.map((c, i) => cell('td', c, i))))))]
}

/** The tabs of a project's page. */
function tabsOf(tabs) {
  return make('nav', { class: 'steps tabs', role: 'tablist' }, ...tabs.map((tab, i) => make('button', {
    role: 'tab', 'aria-selected': String(tab.on), 'data-key': tab.key, tabIndex: tab.on ? 0 : -1,
    onclick: () => post('button', { key: tab.key }),
    onkeydown: (e) => {
      const to = tabs[e.key === 'ArrowLeft' ? i - 1 : e.key === 'ArrowRight' ? i + 1 : -1]
      if (!to) return
      e.preventDefault()
      document.querySelector(`[data-key="${to.key}"]`).focus()
      post('button', { key: to.key })
    },
  }, tab.text)))
}

function tokenLines() {
  const lines = []
  if (view.path) lines.push(make('nav', { class: 'path' }, ...view.path.flatMap((step, i) => [i > 0 && make('span', { 'aria-hidden': 'true' }, '\u203A'),
    step.key ? make('a', { tabIndex: 0, 'data-key': step.key, onclick: () => post('under', { key: step.key }) }, step.text) : make('span', { class: 'here' }, step.text)]).filter(Boolean)))
  if (view.action) lines.push(make('div', { class: 'periods' }, make('button', { class: 'button', 'data-key': view.action.key, onclick: () => post('button', { key: view.action.key }) }, view.action.text)))
  if (view.choices) lines.push(make('div', { class: 'periods' }, ...view.choices.map((c) => make('button', { class: 'button', 'aria-pressed': String(!!c.on), 'data-key': 'choice ' + c.key, onclick: () => post('button', { key: c.key }) }, c.text))))
  if (view.charts) lines.push(make('div', { class: 'charts' }, ...view.charts.map(graphOf)))
  if (view.reads) lines.push(...readsOf(view.reads))
  if (view.limits) lines.push(...limitsOf(view.limits))
  for (const section of view.servers ?? []) lines.push(...serversOf(section))
  return lines.concat((view.tables ?? []).flatMap(tableOf))
}

function draw() {
  // Not under someone who is writing a number, or instructions. A
  // terminal is kept as it is, and may be typed in while it is drawn.
  const writing = document.activeElement
  if (!shell.box?.contains(writing) && (writing?.type === 'number' || writing?.type === 'text' || writing?.tagName === 'TEXTAREA')) return writing.addEventListener('blur', () => setTimeout(draw), { once: true })
  const focused = document.activeElement?.dataset?.key
  const typed = shell.box?.contains(document.activeElement)
  const lines = view.terminal ? terminalOf(view.terminal) : (view.tabs ? [tabsOf(view.tabs)] : []).concat(tokenLines(),
    view.nothing ? [make('div', { class: 'nothing' }, view.nothing)] : [], (view.groups ?? []).flatMap(linesOf), view.done ? doneOf(view.done) : [])
  if (view.note) lines.push(make('div', { class: 'remark' }, view.note))
  main.replaceChildren(...lines)
  main.classList.toggle('terminal', !!view.terminal)
  if (view.terminal) {
    placeTerminal()
    if (typed) shell.term.focus()
  } else document.body.style.height = ''
  if (focused) document.querySelector(`[data-key="${CSS.escape(focused)}"]`)?.focus({ preventScroll: true })
}

function fill(data) {
  const under = parts.get(data.key)
  const fresh = JSON.stringify(data)
  // Told again while it is read, or its text selected.
  if (!under || under.dataset.is === fresh) return
  under.dataset.is = fresh
  const foot = data.link && make('div', { class: 'foot' },
    make('a', { tabIndex: 0, title: data.linkTip, 'data-under': '1', onclick: () => post('under', { key: data.key }) }, data.link))
  under.replaceChildren(...drawBlocks(data.blocks), ...(foot ? [foot] : []))
}

app.addEventListener('message', ({ data }) => {
  if (data.type === 'size') {
    setSize(data)
    restyleTerminal()
  } else if (data.type === 'texts') {
    texts = data.texts
    document.documentElement.lang = data.lang
    setSize(data)
  } else if (data.type === 'view') {
    const tab = (v) => v.tabs?.find((t) => t.on)?.key
    if (tab(view) !== tab(data)) { all = false; scrollTo(0, 0) }
    view = data
    const there = new Set([...(view.groups ?? []), ...(view.done?.groups ?? [])].flatMap(rowsOf).map((r) => r.key))
    for (const key of [...open]) {
      if (there.has(key)) post('open', { key })
      else { open.delete(key); parts.delete(key) }
    }
    draw()
  } else if (data.type === 'details') fill(data)
  else if (data.type === 'output') takeOutput(data)
})

document.addEventListener('keydown', (e) => {
  windowKey(e)
  if (e.key === 'Enter' && e.target.tagName === 'A' && !e.target.href) e.target.click()
})
document.addEventListener('dragover', (e) => e.preventDefault())
document.addEventListener('drop', (e) => e.preventDefault())

post('ready')
