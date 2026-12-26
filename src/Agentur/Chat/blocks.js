// Shared by the chat page, the Changes page and the lists: draws the blocks that Core
// wrote. Only `html` blocks, which are from Markdown, are set as HTML.
// Everything else is text.
'use strict'

const app = window.chrome.webview
let texts = {}

const post = (type, more) => app.postMessage({ type, ...more })
const say = (key, ...values) => values.reduce((t, v, i) => t.replaceAll(`{${i}}`, v), texts[key] ?? key)

function make(tag, props, ...children) {
  const el = document.createElement(tag)
  for (const [name, value] of Object.entries(props ?? {})) {
    if (value === undefined || value === false) continue
    if (name === 'class') el.className = value
    else if (name.startsWith('on')) el.addEventListener(name.slice(2), value)
    else if (name in el) el[name] = value
    else el.setAttribute(name, value)
  }
  el.append(...children.filter((c) => c !== undefined && c !== null && c !== false))
  return el
}
/** Windows' text size, unless the browser has already taken it in, and the user's own from Settings. */
let zoom = 1
let given = []
function setSize({ textScale, scale, size, accentLight, accentDark, picture, colours = {} }) {
  zoom = (Math.abs(devicePixelRatio / scale - textScale) < .05 ? 1 : textScale) * size
  document.documentElement.style.setProperty('--zoom', zoom)
  // The colours of the theme that Agentur has.
  document.documentElement.style.setProperty('--accent-light', accentLight)
  document.documentElement.style.setProperty('--accent-dark', accentDark)
  document.documentElement.classList.toggle('picture', picture)
  // All of them, in one of Agentur's own themes: before those in chat.css.
  for (const name of given) document.documentElement.style.removeProperty(name)
  given = Object.keys(colours)
  for (const name of given) document.documentElement.style.setProperty(name, colours[name])
}
/** A coloured one, named after what it stands for; and a plain sign. */
const icon = (name) => make('img', { class: 'icon', src: `icons/${name}.svg`, alt: '', onerror: (e) => { if (!e.target.src.endsWith('/tool.svg')) e.target.src = 'icons/tool.svg' } })
const sign = (glyph, kind = '') => make('span', { class: 'sign ' + kind, 'aria-hidden': 'true' }, glyph)

// ------------------------------------------------------------ contents

function colour(code, language) {
  if (!language || !hljs.getLanguage(language) || code.textContent.length > 100_000) return
  const result = hljs.highlight(code.textContent, { language, ignoreIllegals: true })
  code.innerHTML = result.value
}

function setHtml(el, html) {
  // Only the parts that changed: what is selected further up stays selected
  // while the answer grows.
  const fresh = make('div')
  fresh.innerHTML = html
  for (const code of fresh.querySelectorAll('pre > code')) colour(code, code.dataset.lang)
  const now = [...fresh.childNodes]
  now.forEach((node, i) => {
    const old = el.childNodes[i]
    if (!old) el.append(node)
    else if (!old.isEqualNode(node)) old.replaceWith(node)
  })
  while (el.childNodes.length > now.length) el.lastChild.remove()
}

// Kinds of files that highlight.js knows by another name.
hljs.registerAliases('xaml vcxproj csproj vbproj fsproj proj props targets filters resx slnx appxmanifest manifest config nuspec wxs cshtml razor vue svelte'.split(' '), { languageName: 'xml' })
hljs.registerAliases('h inl ixx idl rc hlsl glsl ino'.split(' '), { languageName: 'cpp' })
hljs.registerAliases('jsonl jsonc json5 webmanifest ipynb'.split(' '), { languageName: 'json' })
hljs.registerAliases('psm1 psd1'.split(' '), { languageName: 'powershell' })
hljs.registerAliases('editorconfig gitconfig conf env properties'.split(' '), { languageName: 'ini' })

/** Coloured together, so that a comment or a text over several lines is seen
    for what it is, and then a line at a time. */
function colouredLines(texts, language) {
  const plain = () => texts.map((text) => make('span', {}, text))
  if (!language || !hljs.getLanguage(language) || texts.reduce((n, text) => n + text.length, 0) > 400_000) return plain()
  const root = make('div')
  root.innerHTML = hljs.highlight(texts.join('\n'), { language, ignoreIllegals: true }).value
  const lines = [], around = []
  let at
  const begin = () => {
    lines.push(at = make('span'))
    for (const kind of around) { const inner = make('span', { class: kind }); at.append(inner); at = inner }
  }
  const walk = (node) => {
    for (const child of node.childNodes) {
      if (child.nodeType === Node.TEXT_NODE) child.data.split('\n').forEach((part, i) => { if (i) begin(); if (part) at.append(part) })
      else {
        const inner = make('span', { class: child.className })
        around.push(child.className); at.append(inner); at = inner
        walk(child)
        around.pop(); at = at.parentNode
      }
    }
  }
  begin()
  walk(root)
  return lines.length === texts.length ? lines : plain()
}

/** What differs between two versions of a line: places in each, or nothing
    when they have too little in common for it to say anything. */
function changedParts(before, after) {
  const a = before.match(/\w+|\s+|[^\w\s]/g) ?? [], b = after.match(/\w+|\s+|[^\w\s]/g) ?? []
  let start = 0, endA = a.length, endB = b.length
  while (start < endA && start < endB && a[start] === b[start]) ++start
  while (endA > start && endB > start && a[endA - 1] === b[endB - 1]) { --endA; --endB }
  const keptA = a.map((_, i) => i < start || i >= endA), keptB = b.map((_, i) => i < start || i >= endB)
  const n = endA - start, m = endB - start
  if (n * m <= 40_000) {
    const best = Array.from({ length: n + 1 }, () => new Uint16Array(m + 1))
    for (let i = n; i-- > 0;) for (let j = m; j-- > 0;) best[i][j] = a[start + i] === b[start + j] ? best[i + 1][j + 1] + 1 : Math.max(best[i + 1][j], best[i][j + 1])
    for (let i = 0, j = 0; i < n && j < m;) {
      if (a[start + i] === b[start + j]) { keptA[start + i++] = keptB[start + j++] = true }
      else if (best[i + 1][j] >= best[i][j + 1]) ++i
      else ++j
    }
  }
  const ink = (parts, kept) => parts.reduce((sum, part, i) => sum + (kept(i) && part.trim() ? part.length : 0), 0)
  if (ink(a, (i) => keptA[i]) * 2 < Math.min(ink(a, () => true), ink(b, () => true))) return
  const places = (parts, kept) => {
    const found = []
    let at = 0
    parts.forEach((part, i) => {
      if (!kept[i]) found.at(-1)?.[1] === at ? found.at(-1)[1] = at + part.length : found.push([at, at + part.length])
      at += part.length
    })
    return found
  }
  return [places(a, keptA), places(b, keptB)]
}

function markParts(line, places) {
  const walker = document.createTreeWalker(line, NodeFilter.SHOW_TEXT), texts = []
  while (walker.nextNode()) texts.push(walker.currentNode)
  let at = 0
  for (const text of texts) {
    const from = at, all = text.data
    at += all.length
    const inside = places.map(([a, b]) => [Math.max(a, from) - from, Math.min(b, at) - from]).filter(([a, b]) => a < b)
    if (!inside.length) continue
    const parts = []
    let done = 0
    for (const [a, b] of inside) {
      if (a > done) parts.push(all.slice(done, a))
      parts.push(make('mark', {}, all.slice(a, b)))
      done = b
    }
    if (done < all.length) parts.push(all.slice(done))
    text.replaceWith(...parts)
  }
}

/** A change as code: one version under the other, or beside it. */
function drawDiff(block, beside) {
  const rows = block.rows.map(([kind, before, after, text]) => ({ kind, before, after, text: text ?? '' }))
  const numbered = rows.some((r) => r.before || r.after)
  for (let from = 0; from < rows.length;) {
    let to = from
    while (to < rows.length && rows[to].kind !== '~') ++to
    const part = rows.slice(from, to)
    for (const side of ['+', '-']) {
      const its = part.filter((r) => r.kind === side || r.kind === ' ')
      colouredLines(its.map((r) => r.text), block.lang).forEach((line, i) => {
        if (side === '-' && its[i].kind === ' ') its[i].left = line
        else its[i].line = line
      })
    }
    for (let i = 0; i < part.length;) {
      let outs = i
      while (part[outs]?.kind === '-') ++outs
      let ins = outs
      while (part[ins]?.kind === '+') ++ins
      for (let n = 0; n < Math.min(outs - i, ins - outs); ++n) {
        const places = changedParts(part[i + n].text, part[outs + n].text)
        if (!places) continue
        markParts(part[i + n].line, places[0])
        markParts(part[outs + n].line, places[1])
      }
      i = Math.max(ins, i + 1)
    }
    from = to + 1
  }

  const number = (value) => numbered && make('td', { class: 'n' }, value || '')
  const code = (line) => make('td', { class: 'c' }, line)
  const sign = (kind) => make('td', { class: 'k' }, kind === '-' ? '\u2212' : kind)
  const gap = (columns) => make('tr', { class: 'gap' }, make('td', { colSpan: columns }, '\u22EF'))
  const drawn = []
  if (!beside) {
    for (const row of rows)
      drawn.push(row.kind === '~' ? gap(numbered ? 4 : 2)
        : make('tr', { class: row.kind === '+' ? 'in' : row.kind === '-' ? 'out' : '' }, number(row.before), number(row.after), sign(row.kind), code(row.line)))
    return make('table', { class: 'diff' }, make('tbody', {}, ...drawn))
  }
  const half = (row, left) => {
    if (!row) return [numbered && make('td', { class: 'n none' }), make('td', { class: 'c none' })]
    const kind = row.kind === '-' ? ' out' : row.kind === '+' ? ' in' : ''
    const cells = [number(left ? row.before : row.after), code(left && row.left ? row.left : row.line)]
    for (const cell of cells) if (cell) cell.className += kind
    return cells
  }
  for (let i = 0; i < rows.length;) {
    if (rows[i].kind === '~') { drawn.push(gap(numbered ? 4 : 2)); ++i; continue }
    if (rows[i].kind === ' ') { drawn.push(make('tr', {}, ...half(rows[i], true), ...half(rows[i], false))); ++i; continue }
    const outs = [], ins = []
    while (rows[i]?.kind === '-') outs.push(rows[i++])
    while (rows[i]?.kind === '+') ins.push(rows[i++])
    for (let n = 0; n < Math.max(outs.length, ins.length); ++n) drawn.push(make('tr', {}, ...half(outs[n], true), ...half(ins[n], false)))
  }
  const columns = make('colgroup', {}, ...(numbered ? ['n', '', 'n', ''] : ['', '']).map((kind) => make('col', { class: kind })))
  return make('table', { class: 'diff two' }, columns, make('tbody', {}, ...drawn))
}

/** Side by side when there is room, until the user has chosen. */
let besideChosen

/** The whole change over the page, as in an editor. */
const showChange = (block) => openViewer(block.file ?? '').show([block])

/** Over the page, for one file; what is in it may come later. `there`: it is
    on the disk, and can be opened in the editor. */
function openViewer(path, { there = true, closed } = {}) {
  const name = path.split(/[\\/]/).at(-1)
  let blocks, both = false, drawn
  const viewer = make('dialog', { class: 'viewer', 'aria-label': name })
  const place = make('div', { class: 'code', tabIndex: 0 })
  const lines = make('span', { class: 'lines' })
  const turn = make('button', { class: 'button', hidden: true, onclick: () => { besideChosen = !beside(); fill() } }, say('PageSideBySide'))
  const beside = () => both && (besideChosen ?? innerWidth / zoom >= 900)
  const fill = () => {
    if (!blocks || drawn === beside()) return
    drawn = beside()
    turn.setAttribute('aria-pressed', String(drawn))
    place.replaceChildren(...blocks.map((block) => block.t === 'diff' ? drawDiff(block, drawn) : drawBlock(block, true)))
    place.querySelector('.in, .out')?.scrollIntoView({ block: 'center' })
  }
  const show = (fresh) => {
    const rows = fresh.flatMap((block) => block.t === 'diff' ? block.rows : [])
    const added = rows.filter((r) => r[0] === '+').length, removed = rows.filter((r) => r[0] === '-').length
    both = added > 0 && removed > 0
    turn.hidden = !both
    lines.replaceChildren(...[added > 0 && make('span', { class: 'added' }, '+' + added), removed > 0 && make('span', { class: 'removed' }, '\u2212' + removed)].filter(Boolean))
    blocks = fresh
    drawn = undefined
    fill()
  }
  viewer.append(make('header', {}, icon('edit'), make('h2', { title: path }, name),
    lines, make('span', { class: 'room' }), turn, path && there && make('button', { class: 'button', onclick: () => post('file', { path }) }, say('GitOpenFile')),
    make('button', { class: 'shut', title: say('Close'), 'aria-label': say('Close'), onclick: () => viewer.close() }, sign('\uE8BB'))), place)
  // Escape is for the viewer here, and not for the agent.
  viewer.addEventListener('keydown', (e) => { if (e.key === 'Escape') { e.preventDefault(); e.stopPropagation(); viewer.close() } })
  viewer.addEventListener('close', () => { removeEventListener('resize', fill); viewer.remove(); closed?.() })
  addEventListener('resize', fill)
  document.body.append(viewer)
  viewer.showModal()
  place.focus()
  return { show, close: () => viewer.close() }
}

/** Long contents show their beginning, and say so. In a card that asks for
    something they scroll instead: nothing of it may be missed. */
function box(contents, lines, whole, kind = '') {
  const el = make('div', { class: `box ${kind}`, tabIndex: whole ? 0 : -1 }, contents)
  if (whole || lines <= 16) return el
  el.classList.add('cut')
  const more = make('button', { class: 'button more', onclick: () => { el.classList.remove('cut'); more.remove() } }, say('PageShowAll'))
  const both = document.createDocumentFragment()
  both.append(el, more)
  return both
}

function drawBlock(block, whole) {
  switch (block.t) {
    case 'html': {
      const el = make('div', { class: 'md' })
      setHtml(el, block.html)
      return el
    }
    case 'label': return make('div', { class: 'label' }, block.text)
    case 'text': return make('div', { class: 'plain' }, block.text)
    case 'output': return box(make('pre', {}, block.text), block.text.split('\n').length, whole, 'output')
    case 'code': {
      const code = make('code', {}, block.text)
      colour(code, block.lang)
      const lines = block.text.replace(/\n$/, '').split('\n').length
      const pre = make('pre', {}, code)
      if (!block.first) return box(pre, lines, whole)
      const numbers = Array.from({ length: lines }, (_, i) => block.first + i).join('\n')
      return box(make('div', { class: 'numbers' }, make('div', { class: 'n', 'aria-hidden': 'true' }, numbers), pre), lines, whole)
    }
    case 'diff': return box(drawDiff(block), block.rows.length, whole, 'code')
    case 'fields':
      return make('dl', { class: 'fields' }, ...block.rows.flatMap((row) => [make('dt', {}, row.name),
        make('dd', {}, ...(row.blocks ? drawBlocks(row.blocks, whole) : [row.text]))]))
    case 'checks':
      return make('ul', { class: 'checks' }, ...block.items.map((item) => make('li', { class: item.on && 'on' },
        make('span', { class: 'sign', role: 'checkbox', 'aria-checked': String(!!item.on), 'aria-disabled': 'true', 'aria-label': item.text }, item.on ? '\uE73E' : '\uEA3A'), make('span', { 'aria-hidden': 'true' }, item.text))))
    case 'list': return make('ul', { class: 'list' }, ...block.items.map((item) => make('li', {}, ...drawBlocks(item, whole))))
    case 'table':
      return make('div', { class: 'table' }, make('table', {},
        make('thead', {}, make('tr', {}, ...block.head.map((h) => make('th', {}, h)))),
        make('tbody', {}, ...block.rows.map((row) => make('tr', {}, ...row.map((c) => make('td', {}, c)))))))
    case 'links':
      return make('div', { class: 'links' }, ...block.items.map((item) => {
        const link = make('a', { tabIndex: 0 }, item.text)
        if (item.url) link.href = item.url
        if (item.file) link.dataset.file = item.file + (item.line ? ':' + item.line : '')
        return make('div', {}, link, item.note && make('span', {}, item.note))
      }))
    case 'image': return make('img', { src: block.src, alt: '' })
  }
  return make('div')
}
const drawBlocks = (blocks, whole) => (blocks ?? []).map((block) => drawBlock(block, whole))

// --------------------------------------------------------------- both

document.addEventListener('click', (e) => {
  const link = e.target.closest?.('a')
  if (!link) return
  e.preventDefault()
  if (link.dataset.file) post('file', { path: link.dataset.file })
  else if (link.href) post('link', { url: link.href })
})
document.addEventListener('auxclick', (e) => { if (e.target.closest?.('a')) e.preventDefault() })
/** The window's own keys, wherever the focus is. */
function windowKey(e) {
  const letter = e.ctrlKey && !e.altKey
  const key = e.key === 'F6' ? 'F6' : letter && !e.shiftKey && /^[nfw1-4]$/i.test(e.key) ? e.key.toUpperCase() : letter && e.shiftKey && /^g$/i.test(e.key) ? 'G' : ''
  if (key) { e.preventDefault(); post('key', { key }) }
}
