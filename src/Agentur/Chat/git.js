// Draws what has changed in a project (DESIGN.md section 11): what is not
// committed, and beside it the commits, each list scrolling by itself. The
// words, and what there is, come from Core's Git/View. Only Commit and Sync
// change anything, and they ask the host, which has an agent do them.
'use strict'

const main = document.getElementById('view')
const nowHead = document.getElementById('nowHead')
const pastHead = document.getElementById('pastHead')
const chores = document.getElementById('chores')
const fileBox = document.getElementById('files')
const commitBox = document.getElementById('commits')
const past = document.getElementById('past')
const divider = document.getElementById('divider')
const now = document.getElementById('now')

// How much of the room Not committed has, the rest is the commits'. Dragged on
// the line between them, side by side or one above the other, and kept.
const shareKey = 'git.share'
let share = Number(localStorage.getItem(shareKey)) || 0.5
const stacked = () => getComputedStyle(main).flexDirection === 'column'
function setShare(value, keep) {
  const room = main.getBoundingClientRect()
  const size = stacked() ? room.height : room.width
  const least = size > 0 ? Math.min(0.45, (stacked() ? 112 : 80) / size) : 0.1 // each list keeps a little, and the buttons
  share = Math.min(1 - least, Math.max(least, value))
  now.style.flexGrow = String(share)
  past.style.flexGrow = String(1 - share)
  divider.setAttribute('aria-valuenow', String(Math.round(share * 100)))
  if (keep) localStorage.setItem(shareKey, String(share))
}
function placeOf(e) {
  const room = main.getBoundingClientRect()
  return stacked() ? (e.clientY - room.top) / room.height : (e.clientX - room.left) / room.width
}
divider.addEventListener('pointerdown', (e) => {
  if (e.button !== 0) return
  e.preventDefault()
  divider.setPointerCapture(e.pointerId)
  divider.classList.add('dragging')
  document.body.classList.add('resizing')
  document.body.classList.toggle('stacked', stacked())
})
divider.addEventListener('pointermove', (e) => { if (divider.hasPointerCapture(e.pointerId)) setShare(placeOf(e)) })
const stopDrag = () => {
  if (!divider.classList.contains('dragging')) return
  divider.classList.remove('dragging')
  document.body.classList.remove('resizing')
  setShare(share, true)
}
divider.addEventListener('pointerup', stopDrag)
divider.addEventListener('lostpointercapture', stopDrag)
divider.addEventListener('dblclick', () => setShare(0.5, true))
divider.addEventListener('keydown', (e) => {
  const less = stacked() ? 'ArrowUp' : 'ArrowLeft', more = stacked() ? 'ArrowDown' : 'ArrowRight'
  const step = e.shiftKey ? 0.1 : 0.03
  if (e.key === less) setShare(share - step, true)
  else if (e.key === more) setShare(share + step, true)
  else if (e.key === 'Home') setShare(0, true)
  else if (e.key === 'End') setShare(1, true)
  else return
  e.preventDefault()
  e.stopPropagation()
})
// Side by side the line stands; one above the other it lies.
new ResizeObserver(() => {
  divider.setAttribute('aria-orientation', stacked() ? 'horizontal' : 'vertical')
  setShare(share)
}).observe(main)
setShare(share)

let view = {}
const files = new Map() // what is opened: commit and file -> its blocks, or null until they come
const commits = new Map() // opened commits -> their files, or null
let whole // the file that is open over the page: its place, and the viewer
const parts = new Map() // drawn blocks, so that what is selected and scrolled stays
const left = new Set() // files not committed that the user unticked: Commit leaves them out

const keyOf = (file, commit) => `${commit ?? ''}\n${file}`
/** Every file on the list is unticked: there is nothing to commit. */
const noneTicked = () => !!view.files?.length && view.files.every((f) => left.has(f.key))

/** Whether a file not committed goes with Commit. */
function tick(file) {
  return make('input', { type: 'checkbox', class: 'pick', checked: !left.has(file.key), title: say('GitInCommit'),
    'aria-label': `${say('GitInCommit')}: ${file.name}`, 'data-key': 'p' + file.key,
    onchange: (e) => { if (e.target.checked) left.delete(file.key); else left.add(file.key); draw() } })
}

/** All of them at once, on the line with their number. */
function tickAll() {
  const all = view.files ?? []
  const some = all.filter((f) => left.has(f.key)).length
  const box = make('input', { type: 'checkbox', class: 'pick', checked: some === 0, title: say('GitInCommit'),
    'aria-label': `${say('GitInCommit')}: ${view.summary ?? ''}`, 'data-key': 'pall',
    onchange: (e) => { for (const f of all) if (e.target.checked) left.delete(f.key); else left.add(f.key); draw() } })
  box.indeterminate = some > 0 && some < all.length
  return box
}

function toggle(key, label, isOpen, change) {
  return make('button', { 'aria-expanded': String(isOpen), 'aria-label': label, 'data-key': key, onclick: change }, make('span', { 'aria-hidden': 'true' }, '\uE76C'))
}

function fileRow(file, commit) {
  const key = keyOf(file.key, commit)
  const isOpen = files.has(key)
  const label = [file.name, file.folder, file.stateText, file.staged && say('GitStaged'), file.size].filter(Boolean).join(', ')
  const pick = view.pick && commit === undefined
  const row = make('div', { class: pick && left.has(file.key) ? 'row out' : 'row', title: file.tip },
    pick && tick(file),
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
  its.viewer = openViewer(file.key, { closed: () => { if (whole === its) { whole = undefined; post('shut') } } })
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

/** Commit and Sync, and what the agent says while it does them: kept only
 *  until it is closed or the next one begins. */
function choreRows(chore) {
  if (!chore) return []
  const rows = [make('div', { class: 'chores' }, ...chore.buttons.map((button) => {
    const commit = button.id === 'commit'
    // Sync with the commits it would push and pull: "Sync 3↑ 1↓".
    const counts = [button.ahead > 0 && `${button.ahead}↑`, button.behind > 0 && `${button.behind}↓`].filter(Boolean)
    return make('button', {
      class: commit ? 'button main' : 'button', disabled: button.off || (commit && noneTicked()), title: button.tip, 'data-key': 'b' + button.id,
      'aria-label': button.said, onclick: () => post('chore', commit ? { id: button.id, leave: [...left] } : { id: button.id }) },
      button.text, counts.length > 0 && make('span', { class: 'count', 'aria-hidden': 'true' }, counts.join(' ')))
  }))]
  if (!chore.log) return rows
  const lines = chore.log.map((line) => {
    if (line.html !== undefined) {
      const el = make('div', { class: 'md' })
      setHtml(el, line.html)
      return el
    }
    if (line.problem) return make('div', { class: 'problem' }, line.problem)
    return make('div', { class: 'step', title: line.command ?? '' }, line.step && make('span', {}, line.step), line.command && make('code', {}, line.command))
  })
  if (chore.working) {
    lines.push(make('div', { class: 'working', role: 'status' },
      make('span', { class: 'dots', 'aria-hidden': 'true' }, make('i'), make('i'), make('i')), make('span', { class: 'word' }, chore.working)))
  }
  rows.push(make('div', { class: 'log' + (chore.failed ? ' failed' : '') },
    !chore.working && make('button', { class: 'shut', title: say('Close'), 'aria-label': say('Close'), 'data-key': 'unchore', onclick: () => post('unchore') }, ''),
    ...lines))
  return rows
}

/** The heading of the commits, and with more than one branch the choice of
 *  whose: another's are those it would bring if it were merged. Made again
 *  only when the choices change, so that an open list is not closed under
 *  the user while the agents work. */
let branchesDrawn
function drawPastHead() {
  const branches = view.history?.branches
  const drawn = JSON.stringify([view.headings?.commits, branches])
  if (drawn === branchesDrawn) return
  branchesDrawn = drawn
  const title = make('span', {}, view.headings?.commits ?? '')
  if (!branches) return pastHead.replaceChildren(title)
  const pick = make('select', { class: 'branch', 'aria-label': branches.label, title: branches.label, 'data-key': 'branch',
    onchange: (e) => post('branch', { id: e.target.value }) },
    ...branches.choices.map((choice) => make('option', { value: choice.id }, choice.text)))
  pick.value = branches.chosen ?? ''
  pastHead.replaceChildren(title, pick)
}

function draw() {
  const focused = document.activeElement?.dataset?.key
  // Without git there is one list: what the conversation changed.
  const split = !!view.history
  main.classList.toggle('split', split)
  past.hidden = divider.hidden = nowHead.hidden = !split
  nowHead.textContent = view.headings?.now ?? ''
  drawPastHead()
  chores.replaceChildren(...choreRows(view.chore))
  chores.hidden = !view.chore
  const rows = []
  if (view.summary) {
    rows.push(make('div', { class: 'sum' + (view.counting ? ' counting' : '') },
      view.pick && view.files?.length && tickAll(), make('span', {}, view.summary), make('span', { class: 'size' }, view.size ?? '')))
  }
  rows.push(...fileList(view))
  if (view.nothing) rows.push(make('div', { class: 'nothing' }, view.nothing))
  if (view.note) rows.push(make('div', { class: 'remark' }, view.note))
  fileBox.className = view.counting ? 'list counting' : 'list'
  fileBox.replaceChildren(...rows)
  const history = (view.history?.commits ?? []).flatMap(commitRow)
  if (view.history?.nothing) history.push(make('div', { class: 'nothing' }, view.history.nothing))
  commitBox.replaceChildren(...history)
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
      files.clear(); commits.clear(); parts.clear(); left.clear()
      fileBox.scrollTop = commitBox.scrollTop = 0
    }
    view = data
    // What is unticked and committed after all, or gone, is not kept.
    for (const key of [...left]) if (!view.files?.some((f) => f.key === key)) left.delete(key)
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
})
document.addEventListener('dragover', (e) => e.preventDefault())
document.addEventListener('drop', (e) => e.preventDefault())

post('ready')
