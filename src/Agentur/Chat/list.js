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

// ------------------------------------------------------------ servers

/** What is typed for a new server, kept while the page is drawn again. */
const typed = { name: '', command: '' }

/** A project's servers under its Settings: each with Remove, those the folder
 * suggests, and a name and a command for another. */
function runsOf(runs) {
  const row = (r) => make('div', { class: 'row folder' },
    make('span', { class: 'what' }, make('span', { class: 'title', title: r.name }, r.name), make('span', { class: 'about command' }, r.about)),
    make('span', { class: 'tools' }, make('button', { class: 'delete', title: runs.remove, 'aria-label': `${runs.remove}, ${r.name}`, 'data-key': r.key, onclick: () => post('button', { key: r.key }) }, signs.delete)))
  const add = () => {
    if (!typed.command.trim()) return document.querySelector('[data-key="runs command"]')?.focus()
    post('button', { key: `runs new ${typed.name.trim() || typed.command.trim().split(/\s+/).pop()}\n${typed.command.trim()}` })
    typed.name = typed.command = ''
  }
  const field = (key, text, hint, most, wide) => make('label', { class: 'limit' + (wide ? ' wide' : '') }, make('span', {}, text), make('input', {
    type: 'text', placeholder: hint, maxLength: most, value: typed[key], spellcheck: false, 'data-key': 'runs ' + key,
    oninput: (e) => { typed[key] = e.target.value },
    onkeydown: (e) => { if (e.key === 'Enter') { e.preventDefault(); add() } },
  }))
  return [make('h2', {}, runs.name), make('div', { class: 'limits' }, ...runs.rows.map(row),
    runs.none && make('div', {}, runs.none),
    runs.suggested?.length > 0 && make('div', { class: 'periods suggested' }, ...runs.suggested.map((s) =>
      make('button', { class: 'button', 'data-key': s.key, onclick: () => post('button', { key: s.key }) }, s.text))),
    runs.add && field('name', runs.nameText, runs.nameHint, runs.mostName, false),
    runs.add && field('command', runs.commandText, runs.commandHint, runs.mostCommand, true),
    runs.add && make('div', {}, make('button', { class: 'button', 'data-key': 'runs new', onclick: add }, runs.add)),
    runs.full && make('div', { class: 'why' }, runs.full),
    make('div', { class: 'why' }, runs.note))]
}

/** The output of the server on show: kept between drawings, so that what is
 * selected in it stays, and only what is new is added. */
const output = { id: '', first: 0, box: null, lines: [] }
const MostLines = 2000

function outLineOf(line) {
  const el = make('div', { class: 'out' })
  if (typeof line === 'string') el.textContent = line || '​'
  else for (const [text, look] of line) el.append(look ? make('span', { class: look.split(' ').map((l) => 'a-' + l).join(' ') }, text) : text)
  return el
}

function boxOf(server) {
  if (output.id !== server.id || !output.box) {
    output.id = server.id
    output.first = 0
    output.lines = []
    output.box = make('div', { class: 'output', tabIndex: 0, role: 'log', 'aria-label': server.label })
  }
  output.box.dataset.empty = server.empty
  return output.box
}

/** The line being typed for the server on show, kept between drawings as the
 * output is, and those sent before, for Up and Down. */
const typing = { id: '', el: null, sent: [], back: -1 }

function inputOf(server) {
  if (!server.input) return null
  if (typing.id !== server.id || !typing.el) {
    typing.id = server.id
    typing.sent = []
    typing.back = -1
    typing.el = make('input', { type: 'text', spellcheck: false, autocomplete: 'off', 'data-key': 'server input', onkeydown: typeKey })
  }
  typing.el.placeholder = server.input.hint
  typing.el.maxLength = server.input.most
  typing.el.setAttribute('aria-label', server.input.label)
  return make('div', { class: 'typing' }, typing.el)
}

function typeKey(e) {
  const el = e.target
  if (e.key === 'Enter') {
    e.preventDefault()
    // Enter alone too: some ask for it to go on.
    post('button', { key: 'input\n' + el.value })
    if (el.value && typing.sent.at(-1) !== el.value) typing.sent.push(el.value)
    if (typing.sent.length > 50) typing.sent.shift()
    typing.back = -1
    el.value = ''
    if (output.box) output.box.scrollTop = output.box.scrollHeight
  } else if ((e.key === 'ArrowUp' || e.key === 'ArrowDown') && typing.sent.length) {
    e.preventDefault()
    let at = (typing.back < 0 ? typing.sent.length : typing.back) + (e.key === 'ArrowUp' ? -1 : 1)
    if (at < 0) at = 0
    typing.back = at < typing.sent.length ? at : -1
    el.value = typing.back < 0 ? '' : typing.sent[at]
  }
}

function fitBox() {
  const box = output.box
  if (!box?.isConnected) return
  const below = typing.el?.isConnected ? typing.el.parentElement.offsetHeight + 8 : 0
  box.style.height = `${Math.max(160, innerHeight - box.getBoundingClientRect().top - 24 - below)}px`
}
addEventListener('resize', fitBox)

function serverOf(server) {
  return [
    make('div', { class: 'periods' }, ...server.buttons.map((b) => make('button', { class: 'button', 'data-key': b.key, onclick: () => post('button', { key: b.key }) }, b.text))),
    make('div', { class: 'serving' },
      make('div', { class: 'state' + (server.good ? ' good' : server.bad ? ' bad' : ''), role: 'status' }, server.state),
      make('div', { class: 'command' }, server.command),
      server.other && make('div', { class: 'why' }, server.other)),
    boxOf(server),
    inputOf(server),
  ].filter(Boolean)
}

/** What the host sends of the output: those from first on take the place of
 * what is there from first on. */
function takeOutput(data) {
  if (data.id !== output.id || !output.box) return
  const box = output.box
  const following = box.scrollHeight - box.scrollTop - box.clientHeight < 24
  if (data.whole) {
    box.replaceChildren()
    output.lines = []
    output.first = data.first
  }
  // Those that may have changed, the last one being written, go.
  let keep = Math.max(0, data.first - output.first)
  while (output.lines.length > keep) output.lines.pop().remove()
  if (output.lines.length === 0) output.first = data.first
  const made = data.lines.map(outLineOf)
  box.append(...made)
  output.lines.push(...made)
  while (output.lines.length > MostLines) {
    output.lines.shift().remove()
    output.first++
  }
  box.classList.toggle('blank', output.lines.length === 0)
  if (following || data.whole) box.scrollTop = box.scrollHeight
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
  if (view.runs) lines.push(...runsOf(view.runs))
  if (view.limits) lines.push(...limitsOf(view.limits))
  for (const section of view.servers ?? []) lines.push(...serversOf(section))
  return lines.concat((view.tables ?? []).flatMap(tableOf))
}

function draw() {
  // Not under someone who is writing a number, or instructions.
  // A server's line is kept as it is, and may be typed while it is drawn.
  const writing = document.activeElement
  if (writing !== typing.el && (writing?.type === 'number' || writing?.type === 'text' || writing?.tagName === 'TEXTAREA')) return writing.addEventListener('blur', () => setTimeout(draw), { once: true })
  const focused = document.activeElement?.dataset?.key
  const lines = view.server ? serverOf(view.server) : (view.tabs ? [tabsOf(view.tabs)] : []).concat(tokenLines(),
    view.nothing ? [make('div', { class: 'nothing' }, view.nothing)] : [], (view.groups ?? []).flatMap(linesOf))
  if (view.note) lines.push(make('div', { class: 'remark' }, view.note))
  main.replaceChildren(...lines)
  main.classList.toggle('serves', !!view.server)
  if (view.server) {
    output.box.classList.toggle('blank', output.lines.length === 0)
    fitBox()
  }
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
  } else if (data.type === 'texts') {
    texts = data.texts
    document.documentElement.lang = data.lang
    setSize(data)
  } else if (data.type === 'view') {
    const tab = (v) => v.tabs?.find((t) => t.on)?.key
    if (tab(view) !== tab(data)) { all = false; scrollTo(0, 0) }
    view = data
    const there = new Set((view.groups ?? []).flatMap(rowsOf).map((r) => r.key))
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
