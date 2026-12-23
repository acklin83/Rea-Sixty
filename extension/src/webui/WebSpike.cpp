#include "WebSpike.h"

#include "../LogPath.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <string>

namespace uf8::webspike {

namespace {

// ⇨ ROUND 1, MEASURED 23.12.2026 ON THE MAC: the web view comes up, letters and
// paste reach the field, and the space bar never does. REAPER played and stopped
// in all three fields and the hook, registered as "accelerator", was not even
// asked about the space bar. So the question of round 2 is who gets a key first.
//
// One field of the page per way of getting there:
//   A  hook last in line ("accelerator"), answers -1: round 1's result, for comparison
//   B  hook first in line ("<accelerator"), answers -1 (pass the key to the window)
//   C  hook first in line, answers -10 (macOS: process the event raw)
//   D  hook last in line, and "hwnd_info" says: this is a text field
//   E  no hook answer; the window takes plain keys before the menu sees them
struct Variant {
    bool front;         // registered as "<accelerator"
    int  answer;        // what translateAccel returns while our window has the keyboard
    bool hwndInfo;      // hwnd_info answers "text field" and "skip the global hotkey"
    bool windowTakes;   // the platform's window hands plain keys to its field itself
};
constexpr int     kVariants = 5;
constexpr Variant kVariant[kVariants] = {
    {false, -1, false, false},
    {true, -1, false, false},
    {true, -10, false, false},
    {false, -1, true, false},
    {false, 0, false, true},
};
std::atomic<int> g_mode{0};
int              g_hookFront = -1;   // -1 not registered, 0 last in line, 1 first
int              g_infoCalls = 0;
std::atomic<int> g_hookCalls{0};
int              g_sentHookCalls = -1;
int              g_lastPlay      = -1;
bool             g_hookRegistered = false;
bool             g_timerOn = false;
std::string      g_summary;
std::mutex       g_logMx;

const Variant& variant()
{
    const int m = g_mode.load();
    return kVariant[m < 0 || m >= kVariants ? 0 : m];
}

int accelProc(MSG* msg, accelerator_register_t*)
{
    if (!platVisible() || !platIsKey()) return 0;
    const int mode = g_mode.load();
    const int answer = variant().answer;
    if (msg && (msg->message == WM_KEYDOWN || msg->message == WM_SYSKEYDOWN || msg->message == WM_CHAR)) {
        g_hookCalls.fetch_add(1);
        logLine("hook: message 0x%x key 0x%x, field %c, answered %d", static_cast<unsigned>(msg->message),
                static_cast<unsigned>(msg->wParam), "ABCDE"[mode < 0 || mode >= kVariants ? 0 : mode], answer);
    }
    return answer;
}

accelerator_register_t g_accel{accelProc, TRUE, nullptr};

// The place in line. REAPER has no call to move a record, so it is taken out and
// put back under the other name.
void placeHook(bool front)
{
    if (!plugin_register || g_hookFront == (front ? 1 : 0)) return;
    if (g_hookFront >= 0) plugin_register("-accelerator", &g_accel);
    const int rc = plugin_register(front ? "<accelerator" : "accelerator", &g_accel);
    g_hookFront = rc ? (front ? 1 : 0) : -1;
    logLine("keyboard hook %s: %s", front ? "first in line (\"<accelerator\")" : "last in line (\"accelerator\")",
            rc ? "registered" : "REFUSED");
}

// reaper_plugin.h, hwnd_info: 0 = "is this a text field for global hotkeys",
// 1 = "skip the global hotkey here". 0 means "not a window of mine".
int hwndInfoProc(HWND, INT_PTR infoType)
{
    if (!platVisible() || !platIsKey() || !variant().hwndInfo) return 0;
    if (++g_infoCalls <= 40) logLine("hwnd_info asked, type %d, answered 1", static_cast<int>(infoType));
    return (infoType == 0 || infoType == 1) ? 1 : 0;
}

// Its own timer: Rea-Sixty's runs only while a surface is set up, and the test
// has to work on a machine without one.
void timerProc() { tick(); }

// The page. No server in stage 0: the window loads this text and talks over the
// web view's own message channel.
const char* const kPage = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<style>
:root{color-scheme:dark}
body{margin:0;padding:22px 26px;background:#191a1d;color:#f1f2f4;font:14px/1.45 -apple-system,"Segoe UI",system-ui,sans-serif}
h1{font-size:19px;margin:0 0 4px}p{margin:0 0 12px;color:#989da8}
.card{background:#24262c;border:1px solid #30333a;border-radius:10px;padding:14px 16px;margin:0 0 12px}
.row{display:grid;grid-template-columns:160px 1fr 210px;gap:12px;align-items:center;margin:8px 0}
input{height:30px;border-radius:7px;border:1px solid #3d4049;background:#101114;color:#f1f2f4;padding:0 9px;font:inherit;width:100%;box-sizing:border-box}
input:focus{outline:none;border-color:#f2c94c}
.ok{color:#62e07a}.no{color:#ff7a6c}.wait{color:#6c717b}
code{background:#101114;border-radius:4px;padding:1px 5px}
#log{font:12px/1.4 ui-monospace,Menlo,Consolas,monospace;color:#989da8;white-space:pre-wrap;max-height:150px;overflow:auto}
</style></head><body>
<h1>Rea-Sixty web window, stage 0</h1>
<p id="where">…</p>
<div class="card">
 <p>Type <code>a</code>, the space bar, <code>b</code> into each of the five fields. The page scores it and writes the log.</p>
 <div class="row"><span>A: hook last, -1</span><input id="f0" autocomplete="off"><span id="r0" class="wait">waiting</span></div>
 <div class="row"><span>B: hook first, -1</span><input id="f1" autocomplete="off"><span id="r1" class="wait">waiting</span></div>
 <div class="row"><span>C: hook first, -10</span><input id="f2" autocomplete="off"><span id="r2" class="wait">waiting</span></div>
 <div class="row"><span>D: text field info</span><input id="f3" autocomplete="off"><span id="r3" class="wait">waiting</span></div>
 <div class="row"><span>E: window takes keys</span><input id="f4" autocomplete="off"><span id="r4" class="wait">waiting</span></div>
 <div class="row"><span>Paste</span><input id="fp" autocomplete="off" placeholder="paste anything here"><span id="rp" class="wait">waiting</span></div>
</div>
<div class="card"><p style="margin:0">Keys REAPER's hook saw: <b id="hook">0</b> · transport: <b id="play">…</b></p></div>
<div class="card"><div id="log"></div></div>
<script>
const send=(kind,text)=>{const m=kind+'\n'+(text||'');
  if(window.webkit&&webkit.messageHandlers&&webkit.messageHandlers.rs)webkit.messageHandlers.rs.postMessage(m);
  else if(window.chrome&&chrome.webview)chrome.webview.postMessage(m);
  else document.getElementById('where').textContent='No channel to the extension: this page is in a browser.'};
const N=[0,1,2,3,4],L='ABCDE';const st=N.map(()=>({keys:[],moved:0,value:''}));let cur=-1,pasted='';
const log=t=>{const l=document.getElementById('log');l.textContent+=t+'\n';l.scrollTop=l.scrollHeight};
function score(){
  N.forEach(i=>{const s=st[i],el=document.getElementById('r'+i);
    if(!s.value&&!s.keys.length&&!s.moved){el.className='wait';el.textContent='waiting';return}
    const ok=s.value==='a b'&&!s.moved;el.className=ok?'ok':'no';
    el.textContent=(s.value==='a b'?'field got "a b"':'field has "'+s.value+'"')+(s.moved?', REAPER reacted':'')});
  const p=document.getElementById('rp');if(pasted){p.className='ok';p.textContent='paste arrived'}
  send('summary',N.map(i=>L[i]+': value "'+st[i].value+'", keys ['+st[i].keys.join(' ')+'], transport changes '+st[i].moved).join(' | ')+' | paste '+(pasted?'arrived':'not seen'))}
N.forEach(i=>{const f=document.getElementById('f'+i);
  f.addEventListener('focus',()=>{cur=i;send('mode',String(i))});
  f.addEventListener('blur',()=>{if(cur===i)cur=-1});
  f.addEventListener('keydown',e=>{st[i].keys.push(e.key===' '?'Space':e.key);log('field '+L[i]+': keydown '+(e.key===' '?'Space':e.key))});
  f.addEventListener('input',()=>{st[i].value=f.value;score()})});
document.getElementById('fp').addEventListener('focus',()=>{cur=-1;send('mode','0')});
document.getElementById('fp').addEventListener('paste',()=>{pasted='yes';log('paste event arrived');score()});
window.rsNative=(kind,val)=>{
  if(kind==='hook')document.getElementById('hook').textContent=val;
  if(kind==='play'){document.getElementById('play').textContent=val;if(cur>=0){st[cur].moved++;log('transport changed while field '+L[cur]+' had the keyboard: '+val);score()}}
  if(kind==='play0')document.getElementById('play').textContent=val;
  if(kind==='where')document.getElementById('where').textContent=val};
send('ready',navigator.userAgent);
</script></body></html>)HTML";

const char* playName(int s) { return (s & 4) ? "recording" : (s & 2) ? "paused" : (s & 1) ? "playing" : "stopped"; }

std::string jsString(const std::string& s)
{
    std::string o = "'";
    for (const char c : s) {
        if (c == '\'' || c == '\\') { o += '\\'; o += c; }
        else if (c == '\n')         o += "\\n";
        else if (static_cast<unsigned char>(c) >= 0x20) o += c;
    }
    return o + "'";
}

} // namespace

bool windowTakesKeys() { return variant().windowTakes; }

void logLine(const char* fmt, ...)
{
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    const std::string path = uf8::logPath("rea_sixty_web_stage0.log");
    std::lock_guard<std::mutex> lk(g_logMx);
    if (FILE* f = fopen(path.c_str(), "a")) {
        char stamp[32] = "";
        const time_t now = time(nullptr);
        if (const tm* t = localtime(&now)) strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", t);
        fprintf(f, "%s  %s\n", stamp, line);
        fclose(f);
    }
}

void toggle()
{
    if (platVisible()) { platClose(); return; }
    logLine("──── open on %s, REAPER %s ────", platName(), GetAppVersion ? GetAppVersion() : "?");
    g_mode.store(0);
    placeHook(variant().front);
    if (!g_hookRegistered && plugin_register) {
        g_hookRegistered = true;
        const int rc = plugin_register("hwnd_info", reinterpret_cast<void*>(hwndInfoProc));
        logLine("hwnd_info registered: %s", rc ? "yes" : "no");
    }
    g_infoCalls = 0;
    g_hookCalls.store(0);
    g_sentHookCalls = -1;
    g_lastPlay = -1;
    g_summary.clear();
    if (!platOpen(kPage)) { logLine("no web view came up on %s", platName()); return; }
    if (!g_timerOn && plugin_register) {
        plugin_register("timer", reinterpret_cast<void*>(timerProc));
        g_timerOn = true;
    }
}

void tick()
{
    if (!platVisible()) return;
    const int calls = g_hookCalls.load();
    if (calls != g_sentHookCalls) {
        g_sentHookCalls = calls;
        platEval("window.rsNative&&rsNative('hook'," + std::to_string(calls) + ")");
    }
    if (!GetPlayState) return;
    const int play = GetPlayState();
    if (play == g_lastPlay) return;
    const bool first = g_lastPlay < 0;
    g_lastPlay = play;
    if (!first) logLine("transport: %s, our window has the keyboard: %s", playName(play), platIsKey() ? "yes" : "no");
    // Only a change while our window has the keyboard is a key REAPER took from it.
    const char* kind = (!first && platIsKey()) ? "play" : "play0";
    platEval(std::string("window.rsNative&&rsNative('") + kind + "'," + jsString(playName(play)) + ")");
}

void fromPage(const std::string& kind, const std::string& text)
{
    if (kind == "ready") {
        logLine("page is up: %s", text.c_str());
        platEval("window.rsNative&&rsNative('where'," + jsString(std::string("Running in REAPER on ") + platName()
                 + ". Log: " + uf8::logPath("rea_sixty_web_stage0.log")) + ")");
        g_lastPlay = -1;
    } else if (kind == "mode") {
        const int m = atoi(text.c_str());
        g_mode.store(m < 0 || m >= kVariants ? 0 : m);
        placeHook(variant().front);
    } else if (kind == "summary") {
        g_summary = text;
    } else {
        logLine("page: %s %s", kind.c_str(), text.c_str());
    }
}

void windowClosed()
{
    if (!g_summary.empty()) logLine("result: %s", g_summary.c_str());
    logLine("hook saw %d key messages; window closed", g_hookCalls.load());
    g_summary.clear();
    if (g_timerOn && plugin_register) {
        plugin_register("-timer", reinterpret_cast<void*>(timerProc));
        g_timerOn = false;
    }
}

void shutdown()
{
    if (platVisible()) platClose();
    if (g_hookRegistered && plugin_register) {
        if (g_hookFront >= 0) plugin_register("-accelerator", &g_accel);
        g_hookFront = -1;
        plugin_register("-hwnd_info", reinterpret_cast<void*>(hwndInfoProc));
        g_hookRegistered = false;
        logLine("unloaded cleanly");
    }
}

} // namespace uf8::webspike
