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

/** A line for each model and effort, over time. */
function graphOf(chart) {
  const { points, lines, scale, most } = chart, count = points.length
  const x = (i) => (i + .5) / count * 100
  const el = (name, attributes) => {
    const made = document.createElementNS('http://www.w3.org/2000/svg', name)
    for (const [key, value] of Object.entries(attributes)) made.setAttribute(key, value)
    return made
  }
  const svg = el('svg', { viewBox: '0 0 100 100', preserveAspectRatio: 'none', 'aria-hidden': 'true' })
  // The one used most is on top.
  for (let n = lines.length; n-- > 0;) svg.append(el('polyline', { class: 'c' + lines[n].colour, points: points.map((p, i) => `${x(i)},${100 - p.values[n] / most * 100}`).join(' ') }))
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

function chartOf(chart) {
  const most = Math.max(...chart.bars.map((b) => b.value), 1)
  const tip = make('div', { class: 'tip', hidden: true })
  const bars = chart.bars.map((bar, i) => {
    const column = make('span', { class: 'bar', tabIndex: i === chart.bars.length - 1 ? 0 : -1, role: 'img', 'aria-label': `${bar.label}: ${bar.text}` }, make('i'))
    column.firstChild.style.height = bar.value ? `max(2px, ${(bar.value / most) * 100}%)` : '0'
    const show = () => {
      tip.replaceChildren(make('b', {}, bar.text), make('span', {}, bar.label))
      tip.hidden = false
      const at = column.offsetLeft + column.offsetWidth / 2, half = tip.offsetWidth / 2
      tip.style.left = `${Math.min(Math.max(at, half), column.parentNode.offsetWidth - half)}px`
    }
    column.onmouseenter = column.onfocus = show
    column.onmouseleave = column.onblur = () => { tip.hidden = true }
    column.onkeydown = (e) => {
      const to = e.key === 'ArrowLeft' ? column.previousElementSibling : e.key === 'ArrowRight' ? column.nextElementSibling : null
      if (!to?.classList.contains('bar')) return
      e.preventDefault()
      column.tabIndex = -1
      to.tabIndex = 0
      to.focus()
    }
    return column
  })
  return make('section', { class: 'chart' }, make('div', { class: 'name' }, chart.name), make('div', { class: 'total' }, chart.total),
    make('div', { class: 'plot', role: 'group', 'aria-label': chart.name }, ...bars, tip),
    make('div', { class: 'ends', 'aria-hidden': 'true' }, make('span', {}, chart.bars[0].label), chart.bars.length > 1 && make('span', {}, chart.bars.at(-1).label)))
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
  if (view.charts) lines.push(make('div', { class: 'charts' }, ...view.charts.map((c) => c.lines ? graphOf(c) : chartOf(c))))
  if (view.limits) lines.push(...limitsOf(view.limits))
  return lines.concat((view.tables ?? []).flatMap(tableOf))
}

function draw() {
  // Not under someone who is writing a number.
  const writing = document.activeElement
  if (writing?.type === 'number') return writing.addEventListener('blur', () => setTimeout(draw), { once: true })
  const focused = document.activeElement?.dataset?.key
  const lines = (view.tabs ? [tabsOf(view.tabs)] : []).concat(tokenLines(),
    view.nothing ? [make('div', { class: 'nothing' }, view.nothing)] : [], (view.groups ?? []).flatMap(linesOf))
  if (view.note) lines.push(make('div', { class: 'remark' }, view.note))
  main.replaceChildren(...lines)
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
})

document.addEventListener('keydown', (e) => {
  windowKey(e)
  if (e.key === 'Enter' && e.target.tagName === 'A' && !e.target.href) e.target.click()
})
document.addEventListener('dragover', (e) => e.preventDefault())
document.addEventListener('drop', (e) => e.preventDefault())

post('ready')
