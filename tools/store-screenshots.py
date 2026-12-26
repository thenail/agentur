"""Takes the Store's pictures: Agentur with invented projects, off the screen.

    python tools/store-screenshots.py                 every language, light and dark
    python tools/store-screenshots.py sv de           some of them

The real Claude Code runs, but against a pretend model in this script, with a
folder of its own for its settings: no account is used and nothing leaves the
PC. Agentur runs with its own data folder too, far outside the screen, so the
desktop is not disturbed. It needs a Debug build, which alone has the probes,
Claude Code and git. Another Agentur may be open, but not the Debug one.

The projects are made in C:\\Users\\Public\\Agentur demo, a path with nobody's
name in it, and removed afterwards.
"""
import http.server, json, os, shutil, stat, subprocess, sys, threading, time
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'packaging', 'store', 'Screenshots')
WORK = os.path.join(ROOT, 'build', 'store', 'demo')
WORLD = r'C:\Users\Public\Agentur demo'
WIDTH, HEIGHT = 2400, 1350
EXE = os.path.join(ROOT, 'build', 'x64', 'Debug', 'Agentur', 'Agentur.exe')
OURS = f"Get-Process Agentur -EA 0 | ? {{ $_.Path -eq '{EXE}' }}"
LANGUAGES = 'en-us sv da nb fi de fr es it nl pl pt-br pt-pt tr ru ja ko zh-hans zh-hant'.split()

ANSWER = '''The forecast was wrong after midnight because the hours were counted from **local time**, while the service sends them in UTC. In December that is one hour off, so the first hour of the day showed yesterday's value.

I changed two things:

- `readHours` now keeps the times in UTC until they are shown
- The list starts at the current hour, also right after midnight

```js
const first = hours.findIndex((hour) => hour.time >= now)
return hours.slice(first, first + 24)
```

All 42 tests pass, and I added one for the night when the clocks change.'''
OLD = '''export function readHours(answer, now) {
  const hours = answer.hourly.map((hour) => ({
    time: new Date(hour.time).getHours(),
    degrees: Math.round(hour.temperature),
  }))
  return hours.slice(now.getHours())
}
'''
NEW = '''export function readHours(answer, now) {
  const hours = answer.hourly.map((hour) => ({
    time: Date.parse(hour.time + 'Z'),
    degrees: Math.round(hour.temperature),
  }))
  const first = hours.findIndex((hour) => hour.time >= now)
  return hours.slice(first, first + 24)
}
'''
TEST = '''import { readHours } from '../src/forecast.js'

test('the night when the clocks change has every hour', () => {
  const hours = readHours(autumn, Date.UTC(2026, 9, 25))
  expect(hours).toHaveLength(24)
})
'''
W = os.path.join(WORLD, 'Weather')
ASK = 'The forecast is wrong after midnight. Can you fix it?'
# What the user says -> what the pretend model does, a step for each request.
PLAY = {
    ASK: [
        dict(text='I will look at how the hours are read.', calls=[('Read', dict(file_path=W + r'\src\forecast.js')), ('Read', dict(file_path=W + r'\README.md'))]),
        dict(calls=[('Edit', dict(file_path=W + r'\src\forecast.js', old_string=OLD, new_string=NEW))]),
        dict(calls=[('Write', dict(file_path=W + r'\tests\clocks.test.js', content=TEST))]),
        dict(text=ANSWER)],
}


class Model(http.server.BaseHTTPRequestHandler):
    """Anthropic's Messages API, as far as Claude Code needs it here."""
    protocol_version = 'HTTP/1.1'
    left = {}

    def log_message(self, *a): pass

    def js(self, d, code=200):
        b = json.dumps(d).encode()
        self.send_response(code); self.send_header('content-type', 'application/json'); self.send_header('content-length', str(len(b)))
        self.end_headers(); self.wfile.write(b)

    def do_HEAD(self): self.send_response(200); self.send_header('content-length', '0'); self.end_headers()

    def do_GET(self): self.js(dict(data=[]))

    def do_POST(self):
        q = json.loads(self.rfile.read(int(self.headers.get('content-length', 0))) or b'{}')
        if 'count_tokens' in self.path: return self.js(dict(input_tokens=100))
        if '/messages' not in self.path: return self.js({}, 404)
        said = json.dumps(q.get('messages', []), ensure_ascii=False)
        step = dict(text='{"title": "A title"}')
        if q.get('tools'):
            step = dict(text='Done. The change is small, and the tests pass.')
            for ask, steps in PLAY.items():
                if ask in said:
                    left = Model.left.setdefault(ask, list(steps))
                    step = left.pop(0) if left else step
        blocks = ([dict(type='text', text=step['text'])] if step.get('text') else []) + \
            [dict(type='tool_use', id=f'toolu_{time.time_ns()}_{i}', name=n, input=a) for i, (n, a) in enumerate(step.get('calls', []))]
        stop = 'tool_use' if step.get('calls') else 'end_turn'
        m = dict(id=f'msg_{time.time_ns()}', type='message', role='assistant', model=q.get('model'), content=[], stop_reason=None, stop_sequence=None,
                 usage=dict(input_tokens=24000, output_tokens=1, cache_creation_input_tokens=0, cache_read_input_tokens=0))
        if not q.get('stream'): return self.js(dict(m, content=blocks, stop_reason=stop))
        self.send_response(200); self.send_header('content-type', 'text/event-stream'); self.send_header('connection', 'close'); self.end_headers()

        def ev(t, **k): self.wfile.write(f'event: {t}\ndata: {json.dumps(dict(type=t, **k))}\n\n'.encode()); self.wfile.flush()
        try:
            ev('message_start', message=m)
            for i, b in enumerate(blocks):
                if b['type'] == 'text':
                    ev('content_block_start', index=i, content_block=dict(type='text', text=''))
                    ev('content_block_delta', index=i, delta=dict(type='text_delta', text=b['text']))
                else:
                    ev('content_block_start', index=i, content_block=dict(b, input={}))
                    ev('content_block_delta', index=i, delta=dict(type='input_json_delta', partial_json=json.dumps(b['input'])))
                ev('content_block_stop', index=i)
            ev('message_delta', delta=dict(stop_reason=stop, stop_sequence=None), usage=dict(output_tokens=50)); ev('message_stop')
        except OSError: pass
        self.close_connection = True


def remove(folder):
    def free(f, p, e): os.chmod(p, stat.S_IWRITE); f(p)
    # The pages' browser ends a while after the app, and holds its files until then.
    for left in range(30, -1, -1):
        try:
            if os.path.exists(folder): shutil.rmtree(folder, onerror=free)
            return
        except OSError:
            if not left: raise
            time.sleep(1)


def world():
    env = dict(os.environ, GIT_CONFIG_GLOBAL=os.path.join(WORK, 'none.gitconfig'))
    open(env['GIT_CONFIG_GLOBAL'], 'w').close()

    def write(path, text):
        path = os.path.join(WORLD, path); os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, 'w', encoding='utf-8', newline='\n').write(text)
    write(r'Weather\src\forecast.js', OLD)
    write(r'Weather\README.md', '# Weather\n\nThe weather of the next 24 hours, on one line.\n')
    write(r'Recipes\README.md', '# Recipes\n\nWhat to cook with what there is.\n')
    write(r'Garden\README.md', '# Garden\n\nWhen to sow what.\n')
    for name in ('Weather', 'Recipes', 'Garden'):
        for a in (['init', '-b', 'main'], ['config', 'user.name', 'Demo'], ['config', 'user.email', 'demo@example.invalid'],
                  ['config', 'core.autocrlf', 'false'], ['add', '-A'], ['commit', '-m', 'The first version']):
            subprocess.run(['git', *a], cwd=os.path.join(WORLD, name), env=env, check=True, capture_output=True)


SHOT = r'''
param($Exe, $Out, $Folder, $Lang, $Theme, $Say, $W, $High, $After)
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class U { public delegate bool P(IntPtr h, IntPtr l);
[DllImport("user32.dll")] static extern bool EnumWindows(P p, IntPtr l);
[DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
[DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r);
[DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int a, out R r, int s);
[DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr d, uint f);
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int g, uint f);
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
public struct R { public int L, T, Rt, B; }
public static IntPtr Find(uint pid) { IntPtr best = IntPtr.Zero; int most = 0; EnumWindows((h, l) => { uint p; R r; GetWindowThreadProcessId(h, out p);
 if (p == pid && IsWindowVisible(h) && GetWindowRect(h, out r)) { int a = (r.Rt - r.L) * (r.B - r.T); if (a > most) { most = a; best = h; } } return true; }, IntPtr.Zero); return best; } }
'@
[void][U]::SetProcessDPIAware()
$t = [Diagnostics.Stopwatch]::StartNew()
Start-Process $Exe -ArgumentList "--probe-chat=`"$Out`"", "--probe-folder=`"$Folder`"", "--theme=$Theme", "--lang=$Lang", '--probe-away', "`"--probe-say=$Say`""
$h = [IntPtr]::Zero; $ok = 0
# Until it has stayed there: the app puts its window in place more than once.
while ($ok -lt 6 -and $t.Elapsed.TotalSeconds -lt 15) { Start-Sleep -Milliseconds 150
  foreach ($p in Get-Process Agentur -EA 0 | ? { $_.Path -eq $Exe }) { $f = [U]::Find($p.Id); if ($f -eq [IntPtr]::Zero) { continue }
    $r = New-Object U+R; [void][U]::GetWindowRect($f, [ref]$r); if ($r.Rt - $r.L -lt 300) { continue }
    $h = $f; if ($r.L -eq -6000 -and $r.Rt - $r.L -eq $W) { $ok++ } else { $ok = 0; [void][U]::SetWindowPos($f, [IntPtr]1, -6000, 100, $W, $High, 0x10) } } }
while ($t.Elapsed.TotalSeconds -lt $After) { Start-Sleep -Milliseconds 300 }
$r = New-Object U+R; $v = New-Object U+R; [void][U]::GetWindowRect($h, [ref]$r); [void][U]::DwmGetWindowAttribute($h, 9, [ref]$v, 16)
$b = New-Object Drawing.Bitmap ($r.Rt - $r.L), ($r.B - $r.T); $g = [Drawing.Graphics]::FromImage($b); $d = $g.GetHdc(); [void][U]::PrintWindow($h, $d, 2); $g.ReleaseHdc($d)
$b.Save("$Out\window.png"); "$($v.L - $r.L) $($v.T - $r.T) $($v.Rt - $v.L) $($v.B - $v.T)"
'''


def shoot(port, language, theme):
    data, home, out = (os.path.join(WORK, d) for d in ('data', 'claude', 'out'))
    for d in (data, home, out): remove(d); os.makedirs(d)
    Model.left = {}
    json.dump(dict(trustedFolders=[WORLD], recentFolders=[W], lastAgent='claude'), open(os.path.join(data, 'settings.json'), 'w'))
    json.dump(dict(permissions=dict(allow=['Read', 'Edit', 'Write'])), open(os.path.join(home, 'settings.json'), 'w'))
    env = {k: v for k, v in os.environ.items() if not k.startswith(('CLAUDE', 'ANTHROPIC'))}
    env.update(ANTHROPIC_BASE_URL=f'http://127.0.0.1:{port}', ANTHROPIC_API_KEY='pretend-key', CLAUDE_CONFIG_DIR=home, AGENTUR_DATA=data,
               CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC='1', DISABLE_AUTOUPDATER='1')
    garden, recipes = os.path.join(WORLD, 'Garden'), os.path.join(WORLD, 'Recipes')
    say = '|'.join(['box:Add a wind arrow to each hour', f'folder:{garden}', 'Remind me when to sow the tomatoes',
                    f'folder:{recipes}', 'Search by what is in the fridge', f'folder:{recipes}', 'Show how long each recipe takes',
                    f'folder:{W}', ASK, 'changes:1', '+wait:60'])
    script = os.path.join(WORK, 'shot.ps1'); open(script, 'w', encoding='utf-8-sig').write(SHOT)
    r = subprocess.run(['pwsh', '-NoProfile', '-File', script, '-Exe', EXE, '-Out', out, '-Folder', W, '-Lang', language, '-Theme', theme,
                        '-Say', say, '-W', str(WIDTH + 20), '-High', str(HEIGHT + 20), '-After', os.environ.get('SHOT_AFTER', '40')], env=env, capture_output=True, text=True)
    subprocess.run(['pwsh', '-NoProfile', '-Command', OURS + ' | Stop-Process -Force'])
    time.sleep(1)
    if r.returncode or not r.stdout.strip(): sys.exit(r.stderr or 'no window')
    x, y, w, h = map(int, r.stdout.split())
    picture = Image.open(os.path.join(out, 'window.png')).convert('RGB').crop((x + 3, y + 2, x + w - 3, y + h - 3))
    target = os.path.join(OUT, language, f'chat-{theme}.png'); os.makedirs(os.path.dirname(target), exist_ok=True)
    picture.save(target, optimize=True)
    print(language, theme, picture.size, flush=True)


if __name__ == '__main__':
    if subprocess.run(['pwsh', '-NoProfile', '-Command', OURS + ' | % Id'], capture_output=True, text=True).stdout.strip(): sys.exit('Agentur is already running')
    if os.path.exists(WORLD): sys.exit(WORLD + ' is already there')
    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Model)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        for language in [a for a in sys.argv[1:] if a not in ('light', 'dark')] or LANGUAGES:
            for theme in [a for a in sys.argv[1:] if a in ('light', 'dark')] or ('light', 'dark'):
                remove(WORK); os.makedirs(WORK); remove(WORLD); world()
                shoot(server.server_address[1], language, theme)
    finally:
        remove(WORLD)
