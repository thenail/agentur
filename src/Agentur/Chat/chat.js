// Draws the conversation from what Core's Describe made of it, and sends back
// what the user chose. It decides nothing about an answer: Core checks each
// one, and that its request is still open (DESIGN.md sections 8 and 13).
//
// Only `html` blocks, which Core wrote from Markdown, are set as HTML.
// Everything else is text.
'use strict'

const list = document.getElementById('list')
const newest = document.getElementById('newest')
const pending = document.getElementById('pending')
const spoken = document.getElementById('spoken')
const todo = document.getElementById('todo')

let views = new Map() // id -> what it is now
let order = [] // ids at the top level
const drafts = new Map() // id -> an answer not sent yet; kept while the user looks at another chat
const opened = new Set() // ids the user has opened

// --------------------------------------------------------------- items

/** A command, and what it printed. */
const inOut = (blocks, drawn) => make('div', { class: 'io' }, ...blocks.flatMap((block, i) => [
  make('div', { class: 'side' }, i === 0 && block.t === 'code' ? say('PageIn') : i <= 1 ? say('PageOut') : ''), make('div', { class: 'what' }, drawn(block))]))

/** The first lines, or the last: enough to see what it is. */
const Glance = 4
function glance(block, end) {
  const long = (contents, cut) => make('div', { class: `glance ${cut ? (end ? 'end' : 'start') : ''}` }, contents)
  if (block.t === 'diff') return long(drawBlock({ ...block, rows: block.rows.slice(0, Glance * 2) }), block.rows.length > Glance * 2)
  if (block.t !== 'code' && block.t !== 'output') return drawBlock(block)
  const lines = block.text.replace(/\n+$/, '').split('\n'), most = Glance
  const some = (end ? lines.slice(-most) : lines.slice(0, most)).map((line) => line.length > 400 ? line.slice(0, 400) + '\u2026' : line).join('\n')
  const el = long(drawBlock({ ...block, text: some, first: undefined }), lines.length > most)
  // Long lines take several: no more is seen of them.
  requestAnimationFrame(() => { if (el.scrollHeight > el.clientHeight + 1) el.classList.add(end ? 'end' : 'start') })
  return el
}

/** What waits for the user in a sub-agent, or in one that it started. */
const isAsking = (view) => view.kind === 'card' && view.card !== 'task' && (view.open || view.asked)
const askingIn = (id) => [...views.values()].filter((v) => v.parent === id).flatMap((v) => isAsking(v) ? [v] : askingIn(v.id))
const askingCards = new Map() // id -> its element: half an answer is not to be drawn over
function askingCard(view) {
  if (!askingCards.has(view.id)) askingCards.set(view.id, draw(view))
  return askingCards.get(view.id)
}

/** A sub-agent's steps are not in the conversation's own file: they are asked
    for when its line is opened, and again when it has got further. */
const stepsAsked = new Map() // id -> how far it was then
function askSteps(view) {
  if (stepsAsked.get(view.id) === view.state) return
  stepsAsked.set(view.id, view.state)
  post('steps', { item: view.id })
}

/** The agent's own list of what it is to do in this turn. */
const tasksOf = (tasks) => make('ul', { class: 'tasks' }, ...tasks.map((t) => make('li', { class: t.state },
  t.state === 'done' || t.state === 'running' ? icon(t.state === 'done' ? 'done' : 'working') : sign('\uE739'), t.text)))

/** The agent's task list as it is now, on the message box, for as long as
    some of it is left to do. ChatPanel squares the box's corners under it. */
let todoNow
function drawTodo() {
  const view = todoNow
  const shown = Boolean(view?.tasks?.length) && view.state !== 'done'
  if (todo.hidden === shown) {
    todo.hidden = !shown
    post('todo', { shown })
  }
  if (!shown) return todo.replaceChildren()
  const isOpen = opened.has(view.id)
  const focused = todo.contains(document.activeElement)
  todo.replaceChildren(make('button', { 'aria-expanded': String(isOpen), onclick: () => {
    opened.has(view.id) ? opened.delete(view.id) : opened.add(view.id)
    drawTodo()
  } }, icon('todo'), make('span', { class: 'words' }, view.line, view.about && make('span', { class: 'about' }, ' · ' + view.about)), sign('', 'turn')))
  if (isOpen) todo.append(tasksOf(view.tasks))
  if (focused) todo.firstChild.focus()
}
// The way down stands above it.
new ResizeObserver(() => document.documentElement.style.setProperty('--pin', todo.offsetHeight + 'px')).observe(todo)

function activity(view, el) {
  const isOpen = opened.has(view.id)
  const children = view.children ? [...views.values()].filter((v) => v.parent === view.id) : []
  const has = view.body?.length || view.tasks?.length || children.length
  if (isOpen && view.children && (!children.length || stepsAsked.has(view.id))) askSteps(view)
  // Folded or not, the user must see what is asked.
  const asks = isOpen || !children.length ? [] : askingIn(view.id)
  // A change opens as in an editor, and not in the conversation.
  const change = !children.length && view.body?.length === 1 && view.body[0].t === 'diff' && view.body[0].rows.length ? view.body[0] : undefined
  el.className = `act ${view.icon === 'thinking' ? 'thought' : ''} ${view.state} ${isOpen ? 'opened' : view.peek ? 'peek' : asks.length ? 'asks' : ''}`
  const turn = () => {
    if (!has) return
    if (change) return showChange(change)
    opened.has(view.id) ? opened.delete(view.id) : opened.add(view.id)
    refresh(view.id)
  }
  const line = make('button', { class: 'line', ...(change ? { 'aria-haspopup': 'dialog' } : { 'aria-expanded': String(isOpen) }), onclick: turn }, make('span', { class: 'words' }, view.line, view.about && !isOpen && make('span', { class: 'about' }, ' \u00B7 ' + view.about)),
  view.right && make('span', { class: 'size' }, view.right), has ? sign('\uE76C', 'turn') : undefined)
  // The button keeps the focus through an update.
  const focused = el.firstChild === document.activeElement
  const writing = !focused && el.contains(document.activeElement) ? document.activeElement : undefined
  const body = make('div', { class: 'body' })
  if (asks.length) body.append(...asks.map(askingCard))
  else if (!isOpen && view.peek) {
    body.append(...(view.io ? [inOut(view.body, (block) => glance(block, block.t === 'output' && view.peek === 'end'))] : view.body.slice(0, 1).map((block) => glance(block))))
    // Not when words in it are being selected.
    body.addEventListener('click', () => { if (getSelection().isCollapsed) turn() })
  } else if (isOpen && view.tasks) body.append(tasksOf(view.tasks))
  else if (isOpen && view.io) body.append(inOut(view.body, (block) => drawBlock(block)))
  else if (isOpen) {
    if (children.length) {
      const [task, ...rest] = drawBlocks(view.body)
      body.append(...(task ? [task] : []), inside(children), ...rest)
    } else body.append(...drawBlocks(view.body))
  }
  el.replaceChildren(line, body)
  if (focused) line.focus()
  else if (writing?.isConnected) writing.focus({ preventScroll: true })
}

const closed = (view, contents) => [make('div', { class: `closed ${view.state}` }, contents)]

function card(view, el) {
  el.setAttribute('role', 'group')
  el.setAttribute('aria-label', view.title ?? '')
  if (view.card === 'task') return task(view, el)
  // The plan can be read again.
  if (view.card === 'plan' && !view.open && !view.asked && view.body?.length) {
    const said = view.said ? [{ t: 'label', text: view.said }] : []
    return activity({ ...view, icon: view.state === 'denied' ? 'denied' : view.state === 'done' ? 'done' : 'question', about: view.said?.split('\n')[0], body: [...view.body, ...said] }, el)
  }
  if (!view.open && !view.asked) {
    el.className = ''
    const words = make('div', {}, view.answered
      ? make('dl', { class: 'answers' }, ...view.answered.flatMap((a) => [make('dt', {}, a.name), make('dd', {}, a.text)])) : view.line)
    if (view.said) words.append(make('div', { class: 'plain' }, view.said))
    el.replaceChildren(...closed(view, words))
    return
  }
  // Half an answer is not to be drawn over.
  if (el.dataset.drawn) return
  el.dataset.drawn = 'yes'
  el.className = 'card waiting'
  const draft = drafts.get(view.id) ?? {}
  drafts.set(view.id, draft)
  const send = (answer) => {
    for (const button of el.querySelectorAll('button')) button.disabled = true
    post('answer', { item: view.id, answer })
  }
  const top = make('div', { class: 'top' }, make('h2', {}, view.title))
  const words = (key, tag = 'input') => make(tag, { type: tag === 'input' ? 'text' : undefined, value: draft.text ?? '', placeholder: say(key), 'aria-label': say(key),
    oninput: (e) => { draft.text = e.target.value } })

  if (view.asked) {
    // Only to be read: it is answered in the program that asks.
    if (view.card === 'question') question(view, el, top, draft)
    else el.replaceChildren(top, ...drawBlocks(view.body ?? [], true), make('div', { class: 'label' }, view.line))
  } else if (view.card === 'permission') {
    const text = words('PageDenyWhy')
    el.replaceChildren(top, ...drawBlocks(view.body, true), make('div', { class: 'buttons' },
      make('button', { class: 'button main', 'data-choice': 'allow', onclick: () => send({ choice: 'allow' }) }, say('PageAllow')),
      view.always && make('button', { class: 'button', 'data-choice': 'always', onclick: () => send({ choice: 'always' }) }, view.always),
      make('button', { class: 'button', 'data-choice': 'deny', onclick: () => send({ choice: 'deny', text: text.value.trim() }) }, say('PageDeny')), text))
  } else if (view.card === 'plan') {
    const text = words('PageKeepWhat', 'textarea')
    // What is written there goes only with "keep planning": it is not to be lost.
    const update = () => { for (const button of el.querySelectorAll('[data-choice=approve], [data-choice=edits]')) button.disabled = text.value.trim() !== '' }
    text.addEventListener('input', update)
    el.replaceChildren(top, ...drawBlocks(view.body, true), text, make('div', { class: 'buttons' },
      make('button', { class: 'button main', 'data-choice': 'approve', onclick: () => send({ choice: 'approve' }) }, say('PageApprove')),
      make('button', { class: 'button', 'data-choice': 'edits', onclick: () => send({ choice: 'edits' }) }, say('PageApproveEdits')),
      make('button', { class: 'button', 'data-choice': 'keep', onclick: () => send({ choice: 'keep', text: text.value.trim() }) }, say('PageKeep'))))
    update()
  } else if (view.card === 'question') question(view, el, top, draft, send)
  else if (view.fields) form(view, el, top, draft, send)
  else if (view.url) el.replaceChildren(top, ...drawBlocks(view.body, true), make('div', { class: 'buttons' },
    make('button', { class: 'button main', 'data-choice': 'open', onclick: () => post('link', { url: view.url }) }, say('PageOpenLink')),
    make('button', { class: 'button', 'data-choice': 'accept', onclick: () => send({ choice: 'accept' }) }, say('PageDone')),
    make('button', { class: 'button', 'data-choice': 'decline', onclick: () => send({ choice: 'decline' }) }, say('PageDecline'))))
  else el.replaceChildren(top, ...drawBlocks(view.body, true), make('div', { class: 'buttons' },
    make('button', { class: 'button', 'data-choice': 'decline', onclick: () => send({ choice: 'decline' }) }, say('PageDecline'))))
}

/** What a tool, or the agent, wants to be told. Core checks it once more. */
function form(view, el, top, draft, send) {
  draft.values ??= Object.fromEntries(view.fields.map((f) => [f.name, f.default ?? (f.is === 'yes' ? false : f.is === 'choices' ? [] : '')]))
  draft.own ??= {}
  const mine = draft.values
  const between = (f, n) => (f.least === undefined || n >= f.least) && (f.most === undefined || n <= f.most)
  const number = (text) => Number(String(text).trim().replace(',', '.'))
  /** What a field is answered with; undefined when it is left empty, null when it will not do. */
  const valueOf = (f) => {
    const value = draft.own[f.name] !== undefined ? draft.own[f.name].trim() : mine[f.name]
    if (f.is === 'yes') return value
    if (f.is === 'choices') return value.length || f.required ? (between(f, value.length) ? value : null) : undefined
    if (String(value).trim() === '') return undefined
    if (f.is === 'number' || f.is === 'integer') {
      const n = number(value)
      return Number.isFinite(n) && (f.is === 'number' || Number.isInteger(n)) && between(f, n) ? n : null
    }
    if (f.is === 'choice') return value
    if (f.format === 'date-time') return new Date(value).toISOString()
    return between(f, value.length) ? value : null
  }
  const main = make('button', { class: 'button main', 'data-choice': 'accept', onclick: () => {
    const content = {}
    for (const f of view.fields) if (valueOf(f) !== undefined) content[f.name] = valueOf(f)
    send({ choice: 'accept', content })
  } }, say('PageSend'))
  const update = () => { main.disabled = !view.fields.every((f) => { const v = valueOf(f); return v !== null && !(f.required && v === undefined) }) }

  const drawField = (f, i) => {
    const id = `f-${view.id}-${i}`
    const range = f.least !== undefined && f.most !== undefined ? say('PageRange', f.least, f.most)
      : f.least !== undefined ? say('PageLeast', f.least) : f.most !== undefined ? say('PageMost', f.most) : ''
    // How long a text may be is said only when it is short.
    const hint = [f.required && f.is !== 'yes' && say('PageRequired'), (f.is !== 'text' || f.most < 100) && range].filter(Boolean).join(' \u00B7 ')
    const about = f.description && make('small', { id: id + '-d' }, f.description)
    if (f.is === 'yes') {
      return make('label', { class: 'choice' }, make('input', { type: 'checkbox', checked: mine[f.name], onchange: (e) => { mine[f.name] = e.target.checked; update() } }),
        make('span', {}, f.title, about))
    }
    const head = make('div', { class: 'head' }, make(f.options ? 'span' : 'label', { id, htmlFor: f.options ? undefined : id + '-i' }, f.title), hint && make('small', {}, hint), about)
    let field
    if (!f.options) {
      const type = f.format === 'date' ? 'date' : f.format === 'date-time' ? 'datetime-local' : 'text'
      field = make('input', { type, id: id + '-i', value: String(mine[f.name]), inputMode: f.is === 'text' ? undefined : 'decimal',
        'aria-describedby': f.description && id + '-d', oninput: (e) => { mine[f.name] = e.target.value; update() } })
    } else if (f.options.length > 7 && f.is === 'choice' && !f.other) {
      field = make('select', { 'aria-labelledby': id, onchange: (e) => { mine[f.name] = e.target.value; update() } },
        make('option', { value: '' }, say('PageChoose')), ...f.options.map((o) => make('option', { value: o.value, selected: mine[f.name] === o.value }, o.label)))
    } else {
      const many = f.is === 'choices', type = many ? 'checkbox' : 'radio'
      field = make('div', { class: 'choices', role: many ? 'group' : 'radiogroup', 'aria-labelledby': id }, ...f.options.map((o) => make('label', { class: 'choice' },
        make('input', { type, name: id, checked: many ? mine[f.name].includes(o.value) : draft.own[f.name] === undefined && mine[f.name] === o.value, onchange: (e) => {
          if (many) mine[f.name] = f.options.map((each) => each.value).filter((v) => v === o.value ? e.target.checked : mine[f.name].includes(v))
          else { mine[f.name] = o.value; delete draft.own[f.name] }
          update()
        } }), make('span', {}, o.label))))
      if (f.other) {
        const own = make('input', { type, name: id, checked: draft.own[f.name] !== undefined, 'aria-label': say('PageOther'), onchange: () => { draft.own[f.name] = text.value; text.focus(); update() } })
        const text = make('input', { type: 'text', value: draft.own[f.name] ?? '', placeholder: say('PageOther'), 'aria-label': say('PageOther'),
          oninput: () => { own.checked = true; draft.own[f.name] = text.value; update() } })
        field.append(make('div', { class: 'choice' }, own, text))
      }
    }
    return make('div', { class: 'field' }, head, field)
  }
  // A single question is asked by the words above it already.
  const only = view.fields.length === 1 && view.own
  const drawn = view.fields.map(drawField)
  if (only) drawn[0].querySelector?.('.head')?.classList.add('unseen')
  update()
  el.replaceChildren(top, ...drawBlocks(view.body, true), ...drawn, make('div', { class: 'buttons' }, main,
    make('button', { class: 'button', 'data-choice': 'decline', onclick: () => send({ choice: 'decline' }) }, say('PageDecline'))))
}

function question(view, el, top, draft, send) {
  draft.step ??= 0
  draft.answers ??= view.questions.map(() => ({ chosen: [], own: false, other: '' }))
  const isWhole = (a) => a.chosen.length > 0 || (a.own && a.other.trim() !== '')

  const show = (focus) => {
    const q = view.questions[draft.step], mine = draft.answers[draft.step], many = view.questions.length > 1
    const buttons = make('div', { class: 'buttons' })
    const update = () => {
      buttons.replaceChildren(...[
        many && draft.step > 0 && make('button', { class: 'button', onclick: () => { draft.step--; show(true) } }, say('PageBack')),
        many && make('span', { class: 'label' }, say('PageStep', draft.step + 1, view.questions.length)),
        draft.step < view.questions.length - 1
          ? make('button', { class: 'button main end', 'data-choice': 'next', disabled: send && !isWhole(mine), onclick: () => { draft.step++; show(true) } }, say('PageNext'))
          : send && make('button', { class: 'button main end', 'data-choice': 'send', disabled: !draft.answers.every(isWhole), onclick: () => send({
            answers: draft.answers.map((a) => ({ chosen: a.chosen, other: a.own ? a.other.trim() : '' })) }) }, say('PageSend')),
      ].filter(Boolean))
    }
    const preview = make('div', { class: 'preview md' })
    const showPreview = (option) => { preview.hidden = !option?.preview; if (option?.preview) setHtml(preview, option.preview) }
    const other = make('input', { type: 'text', value: mine.other, placeholder: say('PageOther'), 'aria-label': say('PageOther'),
      oninput: () => { mine.other = other.value; if (!mine.own) { mine.own = own.checked = true; if (!q.multi) mine.chosen = [] } update() } })
    const kind = q.multi ? 'checkbox' : 'radio'
    const own = make('input', { type: kind, name: view.id, checked: mine.own, 'aria-label': say('PageOther'), onchange: () => {
      mine.own = own.checked
      if (!q.multi) mine.chosen = []
      if (own.checked) other.focus()
      update()
    } })
    const choices = q.options.map((option) => make('label', { class: 'choice', onmouseenter: () => showPreview(option) },
      make('input', { type: kind, name: view.id, disabled: !send, checked: mine.chosen.includes(option.label), onfocus: () => showPreview(option), onchange: (e) => {
        if (!q.multi) { mine.chosen = [option.label]; mine.own = false }
        else mine.chosen = q.options.map((o) => o.label).filter((l) => l === option.label ? e.target.checked : mine.chosen.includes(l))
        showPreview(option)
        update()
      } }), make('span', {}, option.label, option.description && make('small', {}, option.description))))
    const previews = q.options.some((o) => o.preview)
    showPreview(q.options.find((o) => mine.chosen.includes(o.label)) ?? q.options[0])
    update()
    el.replaceChildren(...[top,
      many && make('div', { class: 'steps', role: 'tablist' }, ...view.questions.map((each, i) => make('button', { role: 'tab',
        'aria-selected': String(i === draft.step), onclick: () => { draft.step = i; show(true) } }, each.header))),
      make('div', { id: 'q-' + view.id }, q.question),
      make('div', { class: `options ${previews ? 'previews' : ''}` },
        make('div', { class: 'choices', role: q.multi ? 'group' : 'radiogroup', 'aria-labelledby': 'q-' + view.id }, ...choices, ...(send ? [make('div', { class: 'choice' }, own, other)] : [])),
        previews && preview),
      buttons, !send && make('div', { class: 'label' }, view.line)].filter(Boolean).map((e) => { if (e.classList.contains('options')) for (const c of [...e.childNodes]) if (c.nodeType === 3) c.remove(); return e }))
    if (focus) el.querySelector('.choice input')?.focus()
  }
  show(false)
}

function task(view, el) {
  if (!view.open) {
    el.className = `act ${view.state}`
    activity({ ...view, icon: 'background' }, el)
    return
  }
  el.className = 'card'
  const use = make('span', { class: 'use end', role: 'img', hidden: true, 'data-of': view.id })
  showUse(use, uses[view.id])
  el.replaceChildren(make('div', { class: 'top' }, make('h2', {}, view.title), make('span', { class: 'status' }, view.status)), ...drawBlocks(view.body),
    make('div', { class: 'buttons' }, make('button', { class: 'button', onclick: (e) => { e.target.disabled = true; post('stopTask', { item: view.id }) } }, say('PageStop')), use))
}

// What Agentur gives an agent from another conversation in its folder, in the
// words of Core::Others::Delivered and Begun: drawn as from that one, not the user.
const fromOther = /^Message from another conversation in this folder, "(.*)" \((.+?), id ([^)]+)\):\n\n([\s\S]*)\n\nThis is from another agent, not from the user\. If it asks something, answer with the tool send of agentur-others, to "[^"]*", and go on with what you were doing\.$/
const begunBeside = /^Note from Agentur, not from the user: another conversation has begun to work in this folder, "(.*)" \((.+?), id ([^)]+)\)\. /

function other(view, el) {
  const message = fromOther.exec(view.text)
  const begun = !message && begunBeside.exec(view.text)
  if (!message && !begun) return false
  const [, title, agent, id] = message ?? begun
  const who = make('div', { class: 'who' }, sign('\uE8BD'), make('span', { class: 'label' }, say(message ? 'PageFromOther' : 'PageNoteAgentur')),
    make('span', { class: 'title', title }, title), make('span', { class: 'agent' }, `${agent} · ${id}`))
  if (el.dataset.time) who.append(make('span', { class: 'time' }, el.dataset.time))
  el.className = message ? 'other' : 'other note'
  el.removeAttribute('data-time')
  el.replaceChildren(who, ...(message ? [make('div', { class: 'text' }, message[4])] : []))
  if (begun) el.title = view.text
  return true
}

function fill(view, el) {
  el.dataset.id = view.id
  if (view.kind === 'user') {
    if (view.time) el.dataset.time = view.time
    else delete el.dataset.time
    if (other(view, el)) return
    el.className = 'user'
    el.textContent = view.text
    // Not a part of the words, for whoever copies them.
    if (view.time) el.dataset.time = view.time
    for (const src of view.images ?? []) el.append(make('img', { src, alt: '' }))
    if (view.files) el.append(make('div', { class: 'files' }, ...view.files.map((f) => { const link = make('a', { tabIndex: 0, title: f.path }, icon('file'), f.name); link.dataset.file = f.path; return link })))
  } else if (view.kind === 'answer') {
    el.className = 'md'
    setHtml(el, view.html)
  } else if (view.kind === 'activity' || view.kind === 'todo') activity(view, el)
  else if (view.kind === 'card') card(view, el)
  else if (view.kind === 'notice') {
    el.className = `notice ${view.bad ? 'bad' : ''}`
    el.replaceChildren(make('div', { class: 'words' }, view.line), ...drawBlocks(view.body),
      ...(progress.retry === view.id ? [make('button', { class: 'button retry', onclick: (e) => { e.target.disabled = true; post('retry', { item: view.id }) } }, say('PageRetry'))] : []))
  }
}

function draw(view) {
  const el = make('div')
  fill(view, el)
  return el
}

const drawnAs = (id) => document.querySelector(`[data-id="${CSS.escape(id)}"]`)

function refresh(id) {
  const view = views.get(id), el = drawnAs(id)
  if (view && el) fill(view, el)
  // Inside a sub-agent's line.
  if (view?.parent) refresh(view.parent)
}

// --------------------------------------------- commands and reads in a row

let runs = [] // as Core sums them up: { id, members, line, failed, icon, running }
let runOf = new Map() // an item's id -> the one it is in
const drawnRuns = new Map() // id -> its element

function fillRun(run, el) {
  const isOpen = opened.has(run.id)
  const state = run.running ? 'running' : run.failed ? 'someFailed' : 'done'
  el.className = `act run ${state} ${isOpen ? 'opened' : ''}`
  el.dataset.run = run.id
  const line = make('button', { class: 'line', 'aria-expanded': String(isOpen), onclick: () => {
    isOpen ? opened.delete(run.id) : opened.add(run.id)
    fillRun(runs.find((r) => r.id === run.id) ?? run, el)
  } }, make('span', { class: 'words' }, run.line),
  run.failed && make('span', { class: 'size bad' }, '\u00B7 ' + run.failed), sign('\uE76C', 'turn'))
  const focused = el.firstChild === document.activeElement
  if (!el.inside) {
    el.inside = make('div', { class: 'body' })
    el.append(line, el.inside)
  } else el.firstChild.replaceWith(line)
  if (focused) line.focus()
}

/** Puts exactly these elements in a place, touching only what differs. */
function arrange(where, wanted) {
  let at = where.firstChild
  for (const el of wanted) {
    if (el === at) at = at.nextSibling
    else where.insertBefore(el, at)
  }
  while (at) {
    const next = at.nextSibling
    at.remove()
    at = next
  }
}

/** The elements of items in their order, with those in a run inside its own. */
function grouped(ids, elementOf, runElement) {
  const wanted = [], inside = new Map()
  for (const id of ids) {
    const run = runOf.get(id)
    if (!run) { wanted.push(elementOf(id)); continue }
    if (!inside.has(run)) {
      const el = runElement(run)
      inside.set(run, [])
      wanted.push(el)
    }
    inside.get(run).push(elementOf(id))
  }
  for (const [run, members] of inside) arrange(runElement(run).inside, members)
  return wanted
}

/** A sub-agent's own. */
function inside(children) {
  const drawn = new Map()
  return make('div', { class: 'inside' }, ...grouped(children.map((c) => c.id), (id) => isAsking(views.get(id)) ? askingCard(views.get(id)) : draw(views.get(id)), (run) => {
    if (!drawn.has(run.id)) {
      const el = make('div')
      fillRun(run, el)
      drawn.set(run.id, el)
    }
    return drawn.get(run.id)
  }))
}

function takeRuns(now) {
  const before = new Map(runs.map((run) => [run.id, JSON.stringify(run)]))
  runs = now
  runOf = new Map(now.flatMap((run) => run.members.map((id) => [id, run])))
  for (const run of now) {
    const el = drawnRuns.get(run.id)
    if (el && before.get(run.id) !== JSON.stringify(run)) fillRun(run, el)
  }
  for (const id of [...drawnRuns.keys()]) if (!now.some((run) => run.id === id)) drawnRuns.delete(id)
}

// ------------------------------------------------------- names of files

/** What is a file only the app can tell: it is asked once for each name, and
    those that are there become links. '' is for one that is not. */
const places = new Map() // a name as written -> where it is
const wantedNames = new Set()
const nameIn = /(?:[A-Za-z]:[\\/])?[\p{L}\p{N}_@.+~\\/-]*\.[A-Za-z]\w{0,11}(?::\d+(?:[:-]\d+)?|#L\d+)?/gu
const nameWhole = /^(?:[A-Za-z]:)?[^<>"|?*:#\n]*\.[A-Za-z]\w{0,11}(?::\d+(?:[:-]\d+)?|#L\d+)?$/
const isElsewhere = (name) => /^[\\/]{2}/.test(name) || name.length > 260

function placeOf(name) {
  if (isElsewhere(name)) return ''
  if (!places.has(name)) {
    if (!wantedNames.size) setTimeout(() => { post('names', { names: [...wantedNames] }); wantedNames.clear() }, 150)
    wantedNames.add(name)
  }
  return places.get(name) ?? ''
}

function nameFiles(el) {
  const link = (name, text) => { const a = make('a', { tabIndex: 0, title: places.get(name) }, text); a.dataset.file = places.get(name); return a }
  const walker = document.createTreeWalker(el, NodeFilter.SHOW_TEXT), found = []
  while (walker.nextNode()) if (!walker.currentNode.parentElement?.closest('a, pre, button')) found.push(walker.currentNode)
  for (const text of found) {
    const all = text.data
    if (!all.includes('.')) continue
    if (text.parentElement.tagName === 'CODE') {
      const name = all.trim()
      if (nameWhole.test(name) && placeOf(name)) text.replaceWith(link(name, all))
      continue
    }
    const parts = []
    let done = 0
    for (const { 0: name, index } of all.matchAll(nameIn)) {
      if (!placeOf(name)) continue
      if (index > done) parts.push(all.slice(done, index))
      parts.push(link(name, name))
      done = index + name.length
    }
    if (!parts.length) continue
    if (done < all.length) parts.push(all.slice(done))
    text.replaceWith(...parts)
  }
}
const nameAll = () => { for (const el of document.querySelectorAll('.md')) nameFiles(el) }

function takePlaces(now) {
  for (const [name, place] of Object.entries(now)) places.set(name, place)
  if (Object.values(now).some(Boolean)) nameAll()
}

/** One that was not there may have been written since. */
function askAgain() {
  const missing = [...places].filter(([, place]) => !place)
  for (const [name] of missing) places.delete(name)
  if (missing.length) nameAll()
}

// ----------------------------------------------------------- following

const page = document.scrollingElement
let following = true
const atEnd = () => page.scrollHeight - page.scrollTop - page.clientHeight < 40
const toEnd = () => { page.scrollTop = page.scrollHeight; following = true; showNewest() }

/** The way down, for as long as the end is not in sight; it stands out when
    something was written there meanwhile. */
let fresh = false
function showNewest() {
  const isThere = following || (!after && atEnd())
  if (isThere) fresh = false
  newest.hidden = isThere
  if (isThere) return
  const text = say(fresh ? 'PageNewest' : 'PageLatest')
  if (newest.lastChild?.textContent !== text) newest.replaceChildren(sign(''), text)
  newest.classList.toggle('fresh', fresh)
}

/** Glides after what is being written, a part of the way left in each frame,
    so that a new line does not make the page jump. */
const still = matchMedia('(prefers-reduced-motion: reduce)')
let gliding = false
function follow() {
  following = true
  showNewest()
  if (still.matches || document.hidden) return toEnd()
  if (gliding) return
  gliding = true
  let before = performance.now()
  const step = (now) => {
    const left = page.scrollHeight - page.clientHeight - page.scrollTop
    if (!following || left < 1) { gliding = false; return }
    // The same pace on every screen: most of the way in a fifth of a second.
    const part = 1 - Math.exp(-Math.min(now - before, 100) / 90)
    before = now
    page.scrollTop += Math.max(1, left * part)
    requestAnimationFrame(step)
  }
  requestAnimationFrame(step)
}

let lastTop = 0
addEventListener('scroll', () => {
  // On its way to the end it is not there yet; only going up is the user's.
  if (atEnd() && !after) following = true
  else if (page.scrollTop < lastTop) following = false
  lastTop = page.scrollTop
  showNewest()
  showAsked()
  more()
})
addEventListener('resize', () => { if (following) toEnd(); else showNewest() })
// What the user opens is to be read: it is nothing new to glide past.
list.addEventListener('click', () => {
  const height = page.scrollHeight
  requestAnimationFrame(() => { if (page.scrollHeight > height && !atEnd()) following = false })
}, true)
// What is opened or folded moves the end without scrolling.
new ResizeObserver(() => showNewest()).observe(list)

/** What the user asked for stays in sight while its answer is read. */
const asked = document.getElementById('asked')
let askedOf, covered = []
function showAsked() {
  askedOf = undefined
  for (let i = order.length; i-- > 0 && !askedOf;) {
    const el = views.get(order[i])?.kind === 'user' && elements.get(order[i])
    if (!el) continue
    const box = el.getBoundingClientRect()
    if (box.bottom < 8) askedOf = el
    // One that is on its way in takes its place.
    else if (box.top < 44) break
  }
  const text = askedOf && views.get(order.find((id) => elements.get(id) === askedOf)).text.trim().split('\n')[0]
  asked.hidden = !text
  if (text && asked.textContent !== text) asked.textContent = text
  // It covers the words, but the dots in the margin would stand beside it.
  const now = text ? [2, 13, 24].flatMap((y) => document.elementsFromPoint(innerWidth / 2, y).filter((el) => el.parentElement === list)) : []
  for (const el of covered) if (!now.includes(el)) el.removeAttribute('data-covered')
  for (const el of now) el.dataset.covered = ''
  covered = now
}
asked.addEventListener('click', () => { following = false; askedOf?.scrollIntoView({ block: 'start' }) })
newest.addEventListener('click', () => { if (after) post('latest'); else follow() })

// ------------------------------------------------------- what there is of it

/** Where to go on reading at either end; empty when there is no more. */
let before = '', after = ''
let asking = false
const elements = new Map() // id -> its element, at the top level

function more() {
  if (asking) return
  if (before && page.scrollTop < 600) { asking = true; post('older', { before }) }
  else if (after && page.scrollHeight - page.scrollTop - page.clientHeight < 600) { asking = true; post('newer', { after }) }
}

let turns = [] // what each turn changed, as Core sums it up
const drawnTurns = new Map() // id -> its element

function fillTurn(turn, el) {
  const isOpen = opened.has(turn.id)
  const counts = ({ added, removed }) => make('span', { class: 'size' }, added > 0 && make('span', { class: 'added' }, '+' + added), added > 0 && removed > 0 && ' ', removed > 0 && make('span', { class: 'removed' }, '\u2212' + removed))
  el.className = `act turnend ${isOpen ? 'opened' : ''}`
  const line = make('button', { class: 'line', 'aria-expanded': String(isOpen), onclick: () => {
    isOpen ? opened.delete(turn.id) : opened.add(turn.id)
    fillTurn(turn, el)
  } }, make('span', { class: 'words' }, turn.line), counts(turn), sign('\uE76C', 'turn'))
  const focused = el.firstChild === document.activeElement
  // All that was done to it in this turn, one after the other.
  const file = (each) => make('button', { class: 'line', title: each.path, 'aria-haspopup': 'dialog',
    onclick: () => openViewer(each.path).show(each.members.flatMap((id) => views.get(id)?.body ?? []).filter((block) => block.t === 'diff')) },
  make('span', { class: 'words' }, each.name, each.where && make('span', { class: 'about' }, ' \u00B7 ' + each.where)), counts(each))
  el.replaceChildren(line, make('div', { class: 'body' }, ...(isOpen ? turn.files.map(file) : [])))
  if (focused) line.focus()
}

function takeTurns(now) {
  const before = new Map(turns.map((turn) => [turn.id, JSON.stringify(turn)]))
  turns = now
  for (const turn of now) {
    const el = drawnTurns.get(turn.id)
    if (!el || before.get(turn.id) !== JSON.stringify(turn)) {
      const fresh = el ?? make('div')
      fillTurn(turn, fresh)
      drawnTurns.set(turn.id, fresh)
    }
  }
  for (const id of [...drawnTurns.keys()]) if (!now.some((turn) => turn.id === id)) drawnTurns.delete(id)
  drawList()
  askAgain()
  if (following) follow()
}

/** With the line of each turn before what the user wrote next. */
function withTurns(wanted) {
  for (const turn of turns) {
    const at = turn.before ? wanted.indexOf(elements.get(turn.before)) : wanted.length
    if (at >= 0) wanted.splice(at, 0, drawnTurns.get(turn.id))
  }
  return wanted
}

function drawList() {
  arrange(list, withTurns(grouped(order, (id) => {
    if (!elements.has(id)) elements.set(id, draw(views.get(id)))
    return elements.get(id)
  }, (run) => {
    if (!drawnRuns.has(run.id)) {
      const el = make('div')
      fillRun(run, el)
      drawnRuns.set(run.id, el)
    }
    return drawnRuns.get(run.id)
  })))
}

function take(message) {
  const isLive = !message.reset && !message.older && !message.newer && !message.under
  if (message.reset) {
    views = new Map()
    order = []
    elements.clear()
    drawnRuns.clear()
    drawnTurns.clear()
    askingCards.clear()
    stepsAsked.clear()
    places.clear()
    turns = []
    runs = []
    runOf = new Map()
    list.replaceChildren()
    todoNow = undefined
    following = true
  }
  if (message.before !== undefined) before = message.before
  if (message.after !== undefined) after = message.after
  if (message.reset) { before = message.before ?? ''; after = message.after ?? '' }
  if (message.reset || message.older || message.newer) asking = false
  if (message.runs) takeRuns(message.runs)
  const height = page.scrollHeight, top = page.scrollTop
  const earlier = []
  let isChanged = (!isLive && !message.under) || Boolean(message.runs)
  for (const view of message.items) {
    // Not in the conversation itself: the turns have it on a line of their own.
    if (view.id === 'todo') { todoNow = view.removed ? undefined : view; continue }
    const known = views.has(view.id)
    if (view.removed) {
      if (!known) continue
      const parent = views.get(view.id).parent
      views.delete(view.id)
      askingCards.delete(view.id)
      if (parent) refresh(parent)
      elements.delete(view.id)
      order = order.filter((id) => id !== view.id)
      isChanged = true
      continue
    }
    views.set(view.id, view)
    if (!isAsking(view)) askingCards.delete(view.id)
    if (view.kind === 'card' && !view.open && !view.asked) drafts.delete(view.id)
    if (view.kind === 'card' && (view.open || view.asked) && !known && view.card !== 'task' && !message.reset) spoken.textContent = view.title
    // Together, when all are here.
    if (message.under) continue
    if (known) refresh(view.id)
    else if (view.parent) refresh(view.parent)
    else {
      (message.older ? earlier : order).push(view.id)
      isChanged = true
      if (isLive) {
        const el = draw(view)
        el.classList.add('new')
        elements.set(view.id, el)
        // Drawing it again sets its class anew, and must not fade it again.
        if (view.kind === 'user') following = true
      }
    }
  }
  order = [...earlier, ...order]
  if (message.under) refresh(message.under)
  if (isChanged) drawList()
  if (message.reset || message.items.some((view) => view.id === 'todo')) drawTodo()
  showPending()
  // From where it was: the browser may have made up for some of it already.
  if (message.under) return
  if (message.older) page.scrollTop = top + page.scrollHeight - height
  else if (message.newer) showNewest()
  else if (message.at) showPlace(message.at)
  else if (following) message.reset ? toEnd() : follow()
  else {
    if (isLive && message.items.some((view) => !view.removed && view.kind !== 'todo')) fresh = true
    showNewest()
  }
  requestAnimationFrame(showAsked)
  if (!isLive) requestAnimationFrame(more)
}

/** What a search found: in sight, and marked for a moment. */
function showPlace(id) {
  const run = runOf.get(id)
  if (run) {
    opened.add(run.id)
    fillRun(run, drawnRuns.get(run.id))
  }
  const el = elements.get(id)
  following = false
  el?.scrollIntoView({ block: 'center' })
  showNewest()
  if (!el) return
  el.classList.add('found')
  setTimeout(() => el.classList.remove('found'), 2500)
}

/** What a command that runs has started takes of the PC, as the rings in the title bar. */
let uses = {} // item id -> its rings and their tip
function showUse(el, use) {
  const rings = use?.rings ?? [], drawn = JSON.stringify(use ?? null)
  if (el.dataset.drawn === drawn) return
  el.dataset.drawn = drawn
  el.hidden = !rings.length
  el.title = use?.about ?? ''
  el.setAttribute('aria-label', el.title)
  el.replaceChildren(...rings.map(({ name, percent }) => make('span', { class: 'meter' },
    make('span', { class: `ring ${percent >= 90 ? 'high' : ''}`, style: `--used: ${percent}%` }, make('i', { class: 'arc' }), make('span', { class: 'number' }, String(Math.round(percent)))),
    make('span', { class: 'name' }, name))))
}

/** At the end for as long as the agent works. */
let progress = {}
function showPending() {
  pending.hidden = !progress.working || after
  // Drawn once: anew it would begin to move from the start each time.
  if (!pending.firstChild) pending.append(make('span', { class: 'dots', 'aria-hidden': 'true' }, make('i'), make('i'), make('i')), make('span', { class: 'word' }), make('span', { class: 'far' }), make('span', { class: 'use', role: 'img', hidden: true }))
  const [, word, far, use] = pending.children
  if (word.textContent !== (progress.text ?? '')) word.textContent = progress.text ?? ''
  showUse(use, progress.use)
  const seconds = Math.max(0, Math.floor((Date.now() - progress.since) / 1000)), two = (n) => String(n).padStart(2, '0')
  const hours = Math.floor(seconds / 3600), minutes = Math.floor(seconds / 60) % 60
  const clock = progress.since ? (hours ? `${hours}:${two(minutes)}` : minutes) + ':' + two(seconds % 60) : ''
  const text = [progress.steps, progress.tokens, clock].filter(Boolean).join(' \u00B7 ')
  if (far.textContent !== text) far.textContent = text
}
setInterval(() => { if (progress.working && !document.hidden) showPending() }, 1000)

// ------------------------------------------------------------- the app

app.addEventListener('message', ({ data }) => {
  if (data.type === 'size') {
    setSize(data)
    if (following) toEnd()
  } else if (data.type === 'texts') {
    texts = data.texts
    document.documentElement.lang = data.lang
    setSize(data)
    showNewest()
    list.setAttribute('aria-label', say('PageConversation'))
  } else if (data.type === 'items') take(data)
  else if (data.type === 'turns') takeTurns(data.turns)
  else if (data.type === 'uses') {
    uses = data.uses
    for (const el of list.querySelectorAll('.use[data-of]')) showUse(el, uses[el.dataset.of])
  }
  else if (data.type === 'places') takePlaces(data.places)
  else if (data.type === 'joined') todo.classList.toggle('joined', data.on)
  else if (data.type === 'look') {
    document.body.classList.toggle('calm', data.calm)
    if (following) toEnd()
  } else if (data.type === 'progress') {
    const was = progress.working, retry = progress.retry
    progress = data
    if (retry !== data.retry) for (const id of [retry, data.retry]) if (id) refresh(id)
    showPending()
    if (following && was !== data.working) toEnd()
  } else if (data.type === 'speak') spoken.textContent = data.text
  else if (data.type === 'place') showPlace(data.id)
})

document.addEventListener('keydown', (e) => {
  if (e.key === 'Escape') post('stop')
  // The window's own keys, wherever the focus is.
  windowKey(e)
  if (e.key === 'Enter' && e.target.tagName === 'A' && !e.target.href) e.target.click()
})
document.addEventListener('contextmenu', (e) => {
  post('menu', { item: e.target.closest?.('[data-id]')?.dataset.id ?? '' })
})
// A file dropped on the page goes with the message; it must not replace the page.
document.addEventListener('dragover', (e) => e.preventDefault())
document.addEventListener('drop', (e) => {
  e.preventDefault()
  if (e.dataTransfer.files.length) app.postMessageWithAdditionalObjects({ type: 'files' }, e.dataTransfer.files)
})

post('ready')
