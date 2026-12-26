// Draws what has changed in a project (DESIGN.md section 11). The words, and
// what there is, come from Core's Git/View; nothing here can change a file.
'use strict'

const tabs = document.getElementById('tabs')
const main = document.getElementById('view')

let view = {}
const files = new Map() // what is opened: commit and file -> its blocks, or null until they come
const commits = new Map() // opened commits -> their files, or null
let whole // the file that is open over the page: its place, and the viewer
const parts = new Map() // drawn blocks, so that what is selected and scrolled stays

const keyOf = (file, commit) => `${commit ?? ''}\n${file}`

function toggle(key, label, isOpen, change) {
  return make('button', { 'aria-expanded': String(isOpen), 'aria-label': label, 'data-key': key, onclick: change }, make('span', { 'aria-hidden': 'true' }, '\uE76C'))
}

function fileRow(file, commit) {
  const key = keyOf(file.key, commit)
  const isOpen = files.has(key)
  const label = [file.name, file.folder, file.stateText, file.staged && say('GitStaged'), file.size].filter(Boolean).join(', ')
  const row = make('div', { class: 'row', title: file.tip },
    make('span', { class: `letter ${file.state}`, title: file.stateText, 'aria-hidden': 'true' }, file.letter),
    make('a', { class: file.state === 'deleted' ? 'name gone' : 'name', role: 'button', tabIndex: 0, 'aria-haspopup': 'dialog', onclick: () => openWhole(file, commit) }, file.name),
    file.folder && make('span', { class: 'folder', title: file.folder }, file.folder),
    file.staged && make('span', { class: 'staged', title: say('GitStaged') }, '\uE73E'),
    make('span', { class: 'size' }, file.size ?? ''),
    toggle(key, label, isOpen, () => {
      if (files.delete(key)) parts.delete(key)
      else { files.set(key, null); ask(file.key, commit) }
      draw()
    }))
  if (!isOpen) return [row]
  if (!parts.has(key)) parts.set(key, make('div', { class: 'under' }))
  return [row, parts.get(key)]
}
const ask = (file, commit) => post('open', { id: file, commit: commit ?? '' })

/** All of the file with what has changed in it, in the room of the chat. */
function openWhole(file, commit) {
  whole?.viewer.close()
  const its = { key: keyOf(file.key, commit) }
  its.viewer = openViewer(file.key, { there: file.state !== 'deleted', closed: () => { if (whole === its) { whole = undefined; post('shut') } } })
  whole = its
  post('whole', { id: file.key, commit: commit ?? '' })
}

function fileList(from, commit) {
  const rows = (from.files ?? []).flatMap((file) => fileRow(file, commit))
  if (from.more) rows.push(make('div', { class: 'remark' }, from.more))
  return rows
}

function commitRow(commit) {
  const isOpen = commits.has(commit.id)
  const label = [commit.title, commit.unpushed, commit.when, commit.files].filter(Boolean).join(', ')
  const row = make('div', { class: 'row' },
    make('span', { class: 'title', title: commit.title }, commit.title),
    commit.unpushed && make('span', { class: 'to' }, commit.unpushed),
    make('span', { class: 'when' }, [commit.files, commit.when].filter(Boolean).join(' · ')),
    toggle('c' + commit.id, label, isOpen, () => {
      if (!commits.delete(commit.id)) { commits.set(commit.id, null); post('commit', { id: commit.id }) }
      draw()
    }))
  if (!isOpen) return [row]
  return [row, make('div', { class: 'under files' }, ...fileList(commits.get(commit.id) ?? {}, commit.id))]
}

function draw() {
  const focused = document.activeElement?.dataset?.key
  tabs.hidden = (view.tabs ?? []).length < 2
  tabs.replaceChildren(...(view.tabs ?? []).map((tab) => make('button', { role: 'tab', 'aria-selected': String(!!tab.on), 'data-key': 't' + tab.id, tabIndex: tab.on ? 0 : -1,
    onclick: () => post('tab', { id: tab.id }) }, tab.text)))
  const rows = []
  if (view.summary) rows.push(make('div', { class: 'sum' + (view.counting ? ' counting' : '') }, make('span', {}, view.summary), make('span', { class: 'size' }, view.size ?? '')))
  rows.push(...fileList(view), ...(view.commits ?? []).flatMap(commitRow))
  if (view.nothing) rows.push(make('div', { class: 'nothing' }, view.nothing))
  if (view.note) rows.push(make('div', { class: 'remark' }, view.note))
  main.className = view.counting ? 'counting' : ''
  main.replaceChildren(...rows)
  if (focused) document.querySelector(`[data-key="${CSS.escape(focused)}"]`)?.focus({ preventScroll: true })
}

app.addEventListener('message', ({ data }) => {
  if (data.type === 'size') {
    setSize(data)
  } else if (data.type === 'texts') {
    texts = data.texts
    document.documentElement.lang = data.lang
    setSize(data)
  } else if (data.type === 'view') {
    if (data.key !== view.key) {
      whole?.viewer.close()
      files.clear(); commits.clear(); parts.clear()
      document.scrollingElement.scrollTop = 0
    }
    view = data
    // What is open may be different now; what is in a commit stays as it is.
    for (const key of [...files.keys()].filter((k) => k.startsWith('\n'))) {
      const file = key.slice(1)
      if (view.files?.some((f) => f.key === file)) { if (!view.counting) ask(file) } else { files.delete(key); parts.delete(key) }
    }
    draw()
  } else if (data.type === 'shut') whole?.viewer.close()
  else if (data.key !== view.key) return
  else if (data.type === 'commit' && commits.has(data.id)) {
    commits.set(data.id, data)
    draw()
  } else if (data.type === 'file') {
    const key = keyOf(data.id, data.commit)
    if (data.whole) {
      if (whole?.key === key) whole.viewer.show(data.blocks)
      return
    }
    if (!files.has(key)) return
    const fresh = JSON.stringify(data.blocks)
    if (files.get(key) === fresh) return
    files.set(key, fresh)
    parts.get(key)?.replaceChildren(...drawBlocks(data.blocks, true))
  }
})

document.addEventListener('keydown', (e) => {
  if (e.key === 'Escape') post('close')
  windowKey(e)
  if (e.key === 'Enter' && e.target.tagName === 'A' && !e.target.href) e.target.click()
  if (e.target.role === 'tab' && (e.key === 'ArrowRight' || e.key === 'ArrowLeft')) {
    const next = e.key === 'ArrowRight' ? e.target.nextElementSibling : e.target.previousElementSibling
    if (next) { next.focus(); next.click() }
  }
})
document.addEventListener('dragover', (e) => e.preventDefault())
document.addEventListener('drop', (e) => e.preventDefault())

post('ready')
