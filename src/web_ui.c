/*
 * Embedded HTTP web app for XInputPS5 (port 8080).
 *
 * Served directly from the payload with no external dependencies so it works
 * offline on a local network from a phone, PC, or the PS5 browser.
 */

#include "../include/web_ui.h"
#include "../include/debug_log.h"
#include "../include/transport/usb.h"
#include "../src/bt/profiles.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define WEB_CLIENTS 8
#define REQ_MAX     8192
#define REQ_TIMEOUT 3000

typedef struct {
    int      fd;
    uint64_t start_ms;
    int      len;
    char     buf[REQ_MAX + 1];
} WebClient;

static WebUiConfig g_cfg;
static int         g_listen_fd = -1;
static WebClient   g_clients[WEB_CLIENTS];

/* Single-page app served at GET / */
static const char k_html_part1[] =
"<!doctype html><html lang='en'><head><meta charset='utf-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>XInputPS5</title><style>"
":root{--bg:#0d1117;--card:#161b22;--bd:#30363d;--tx:#e6edf3;--mu:#8b949e;"
"--ac:#2f81f7;--ok:#238636;--ok2:#2ea043;--warn:#d29922;--bad:#f85149;--xb:#107c10}"
"*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--tx);"
"font:15px/1.45 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;padding:16px}"
".wrap{max-width:860px;margin:0 auto}"
"h1{margin:0 0 4px;font-size:22px}h2{margin:0 0 10px;font-size:16px;font-weight:600}"
".sub{color:var(--mu);font-size:13px;margin-bottom:14px}"
".card{background:var(--card);border:1px solid var(--bd);border-radius:10px;padding:14px;margin-bottom:14px}"
".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(130px,1fr));gap:8px}"
".stat{background:#0d1117;border:1px solid var(--bd);border-radius:8px;padding:8px 10px}"
".stat .k{font-size:11px;color:var(--mu);text-transform:uppercase;letter-spacing:.04em}"
".stat .v{font-size:14px;font-weight:600;margin-top:2px}"
".ok{color:#3fb950}.warn{color:#e3b341}.bad{color:#ff7b72}"
".row{display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-bottom:10px}"
"button{border:1px solid var(--bd);background:#21262d;color:var(--tx);padding:9px 14px;"
"border-radius:8px;font:600 14px system-ui,sans-serif;cursor:pointer}"
"button:hover{filter:brightness(1.12)}button:disabled{opacity:.5;cursor:not-allowed}"
".btn-p{background:var(--ac);border-color:var(--ac);color:#fff}"
".btn-ok{background:var(--ok);border-color:var(--ok2);color:#fff;padding:10px 18px;font-size:15px}"
".btn-d{background:#3c1618;border-color:#6e2428;color:#ff9b95}"
".list{display:flex;flex-direction:column;gap:8px}"
".item{display:flex;justify-content:space-between;align-items:center;gap:12px;flex-wrap:wrap;"
"background:#0d1117;border:1px solid var(--bd);border-radius:8px;padding:10px 12px}"
".name{font-weight:600}.meta{font-size:12px;color:var(--mu);margin-top:2px}"
".badge{display:inline-block;padding:1px 7px;border-radius:99px;font-size:11px;font-weight:600;margin-left:6px}"
".b-xb{background:var(--xb);color:#fff}.b-gp{background:#1f6feb;color:#fff}"
".b-tr{background:#30363d;color:#c9d1d9}.b-hid{background:#6e40c9;color:#fff}"
".tip{font-size:13px;color:var(--mu);margin:0 0 10px}"
"label.chk{font-size:13px;color:var(--mu);display:flex;gap:6px;align-items:center;cursor:pointer}"
"pre{margin:0;background:#010409;border:1px solid var(--bd);border-radius:8px;padding:10px;"
"font:12px/1.4 ui-monospace,Consolas,monospace;max-height:300px;overflow:auto;white-space:pre-wrap}"
".toast{position:fixed;bottom:16px;right:16px;background:#1f6feb;color:#fff;padding:10px 14px;"
"border-radius:8px;font-weight:600;display:none;max-width:90vw}"
".empty{color:var(--mu);font-size:13px;padding:4px 0}"
"</style></head><body><div class='wrap'>"
"<h1>XInputPS5</h1>"
"<div class='sub'>Wireless Xbox Bluetooth + USB controller bridge for PS5</div>"
"<div class='card'><div class='grid'>"
"<div class='stat'><div class='k'>Version</div><div class='v' id='s-ver'>-</div></div>"
"<div class='stat'><div class='k'>/dev/hid</div><div class='v' id='s-hid'>-</div></div>"
"<div class='stat'><div class='k'>Bluetooth</div><div class='v' id='s-bt'>-</div></div>"
"<div class='stat'><div class='k'>USB Devs</div><div class='v' id='s-usb'>0</div></div>"
"<div class='stat'><div class='k'>Uptime</div><div class='v' id='s-up'>0s</div></div>"
"</div><div id='bt-reason' class='meta bad' style='margin-top:8px'></div></div>"
"<div class='card'><h2>Wireless Xbox Controllers (Bluetooth)</h2>"
"<p class='tip'>Turn on your Xbox One S / Series X|S controller, then hold the Pair button on top until the Xbox logo flashes rapidly. Press <b>Scan</b>, then press <b>Connect</b> on your controller.</p>"
"<div class='row'>"
"<button class='btn-p' id='btn-scan' onclick='scan()'>Scan (60 s)</button>"
"<button id='btn-stop-scan' onclick='stopScan()' style='display:none'>Stop Scan</button>"
"<button id='btn-pair' onclick='autoPair()'>Auto-Pair First Pad</button>"
"<button id='btn-retry' onclick='retryBt()' style='display:none'>Retry Bluetooth</button>"
"<label class='chk'><input type='checkbox' id='show-all' onchange='render()'>Show all Bluetooth devices</label>"
"</div>"
"<div id='scan-status' class='meta' style='margin-bottom:8px'></div>"
"<div class='list' id='found-list'><div class='empty'>Press Scan to look for wireless controllers.</div></div></div>"
"<div class='card'><h2>Connected Controllers (Virtual DualSense)</h2>"
"<div class='list' id='conn-list'><div class='empty'>No controllers connected yet.</div></div></div>"
"<div class='card'><h2>Paired Bluetooth Controllers</h2>"
"<div class='list' id='paired-list'><div class='empty'>None saved.</div></div></div>"
"<div class='card'><h2>USB Devices</h2>"
"<div class='list' id='usb-list'><div class='empty'>None scanned.</div></div></div>"
"<div class='card'><div class='row' style='justify-content:space-between;margin-bottom:8px'>"
"<h2 style='margin:0'>Startup &amp; Live Debug Log</h2>"
"<div><button onclick='copyLog()'>Copy Log</button> "
"<button class='btn-d' id='btn-stop' onclick='stopPayload()'>Stop Payload</button></div></div>"
"<pre id='log'>Loading...</pre></div>"
"</div><div class='toast' id='toast'></div>";

static const char k_html_part2[] =
"<script>"
"let S=null,stopArm=0;"
"const $=id=>document.getElementById(id);"
"function esc(s){return String(s==null?'':s).replace(/[&<>\"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','\"':'&quot;',\"'\":'&#39;'}[c]));}"
"function toast(m,bad){const t=$('toast');t.textContent=m;t.style.background=bad?'#da3633':'#1f6feb';t.style.display='block';clearTimeout(t._tm);t._tm=setTimeout(()=>t.style.display='none',3200);}"
"async function post(url){"
"try{const r=await fetch(url,{method:'POST',headers:{'X-XInputPS5':'1'}});"
"const j=await r.json().catch(()=>({}));"
"if(!r.ok)toast(j.error||('HTTP '+r.status),true);return r.ok;}"
"catch(e){toast('Request failed',true);return false;}}"
"async function scan(){if(await post('/api/bt/scan'))toast('Scanning for wireless controllers...');refresh();}"
"async function stopScan(){await post('/api/bt/scan/stop');refresh();}"
"async function autoPair(){if(await post('/api/bt/pair'))toast('Auto-pair active for 60s');refresh();}"
"async function retryBt(){if(await post('/api/bt/retry'))toast('Retrying Bluetooth chip...');refresh();}"
"async function connectPad(addr){"
"toast('Connecting to '+addr+'...');"
"if(await post('/api/bt/connect?addr='+encodeURIComponent(addr)))toast('Connecting! Watch PS5 notifications.');"
"refresh();}"
"async function forgetPad(addr){if(await post('/api/bt/forget?addr='+encodeURIComponent(addr)))toast('Forgot '+addr);refresh();}"
"async function discPad(slot){if(await post('/api/bt/disconnect?slot='+slot))toast('Disconnecting slot '+slot);refresh();}"
"async function pressPs(slot){if(await post('/api/pad/ps?slot='+slot))toast('PS button pulsed on slot '+slot);}"
"async function rumble(slot){if(await post('/api/bt/rumble?slot='+slot))toast('Rumble test sent');}"
"async function stopPayload(){const b=$('btn-stop');if(!stopArm){stopArm=1;b.textContent='Click again to Stop';setTimeout(()=>{stopArm=0;b.textContent='Stop Payload';},4000);return;}stopArm=0;if(await post('/api/stop'))toast('Payload stopping...');}"
"async function copyLog(){try{await navigator.clipboard.writeText($('log').textContent);toast('Log copied');}catch(e){toast('Copy blocked by browser',true);}}"
"function render(){"
"if(!S)return;"
"$('s-ver').textContent='v'+S.version+' (pid '+S.pid+')';"
"$('s-hid').innerHTML=S.hidOk?'<span class=ok>OK</span>':'<span class=bad>ERR '+S.hidErrno+'</span>';"
"const bm={ok:['ok','READY'],trying:['warn','INIT...'],failed:['bad','FAILED']}[S.btState]||['warn',S.btState];"
"$('s-bt').innerHTML='<span class='+bm[0]+'>'+bm[1]+'</span>';"
"$('s-usb').textContent=S.usb.length;"
"$('s-up').textContent=S.uptimeSec+'s';"
"$('bt-reason').textContent=S.btState==='ok'&&S.btAddr?'BT chip address: '+S.btAddr:(S.btReason||'');"
"$('btn-retry').style.display=S.btState==='failed'?'inline-block':'none';"
"$('btn-scan').disabled=S.btState!=='ok';"
"$('btn-pair').disabled=S.btState!=='ok';"
"$('btn-stop-scan').style.display=S.scanLeft>0?'inline-block':'none';"
"$('scan-status').textContent=S.scanLeft>0?('Scanning... '+S.scanLeft+'s left'):(S.pairLeft>0?('Auto-pairing... '+S.pairLeft+'s left'):'Idle');"
"const showAll=$('show-all').checked;"
"const f=(S.found||[]).slice().sort((a,b)=>(b.isXbox-a.isXbox)||(b.isGamepad-a.isGamepad)||(b.rssi-a.rssi));"
"const vis=showAll?f:f.filter(d=>d.isXbox||d.isGamepad);"
"const fl=$('found-list');"
"if(!vis.length){fl.innerHTML='<div class=empty>'+(S.scanLeft>0?(f.length?'Only non-gamepad devices seen so far (enable Show all to view).':'Listening for Xbox controllers in pairing mode...'):'Press Scan to look for wireless controllers.')+'</div>';}"
"else{fl.innerHTML=vis.map(d=>{"
"const nm=d.name||(d.isXbox?'Xbox Wireless Controller':(d.isGamepad?'Bluetooth Gamepad':'Bluetooth Device'));"
"const bg=(d.isXbox?'<span class=\"badge b-xb\">XBOX</span>':'')+(d.isGamepad&&!d.isXbox?'<span class=\"badge b-gp\">GAMEPAD</span>':'')+'<span class=\"badge b-tr\">'+(d.le?'BLE':'Classic')+'</span>'+(d.hasHid?'<span class=\"badge b-hid\">HID</span>':'');"
"const rs=d.rssi?(' &middot; '+d.rssi+' dBm'):'';"
"return '<div class=item><div><div class=name>'+esc(nm)+bg+'</div><div class=meta>'+esc(d.addr)+rs+'</div></div><button class=btn-ok onclick=\"connectPad(\\''+esc(d.addr)+'\\')\">Connect</button></div>';}).join('');}"
"const cl=$('conn-list');"
"cl.innerHTML=!S.connected.length?'<div class=empty>No controllers connected yet.</div>':S.connected.map(c=>{"
"const bt=c.transport==='BT';"
"const bat=c.battery>=0?(' &middot; Battery '+c.battery+'%'+(c.charging?' (charging)':'')):'';"
"return '<div class=item><div><div class=name>Slot '+(c.slot+1)+': '+esc(c.name)+'<span class=\"badge b-tr\">'+c.transport+'</span></div><div class=meta>vpad '+c.vpadHandle+' &middot; '+c.reports+' reports'+(c.addr?(' &middot; '+esc(c.addr)):'')+bat+'</div></div><div class=row style=\"margin:0\"><button onclick=\"pressPs('+c.slot+')\">Press PS</button>'+(bt?'<button onclick=\"rumble('+c.btSlot+')\">Rumble</button><button class=btn-d onclick=\"discPad('+c.btSlot+')\">Disconnect</button>':'')+'</div></div>';}).join('');"
"const pl=$('paired-list');"
"pl.innerHTML=!S.paired.length?'<div class=empty>None saved yet.</div>':S.paired.map(p=>{"
"const st=p.connected?'<span class=\"badge b-xb\">Connected</span>':'';"
"return '<div class=item><div><div class=name>'+esc(p.name)+st+'<span class=\"badge b-tr\">'+(p.le?'BLE':'Classic')+'</span></div><div class=meta>'+esc(p.addr)+' &middot; '+esc(p.vid)+':'+esc(p.pid)+'</div></div><button class=btn-d onclick=\"forgetPad(\\''+esc(p.addr)+'\\')\">Forget</button></div>';}).join('');"
"const ul=$('usb-list');"
"ul.innerHTML=!S.usb.length?'<div class=empty>No /dev/ugen* devices recorded.</div>':S.usb.map(u=>{"
"return '<div class=item><div><div class=name>ugen'+esc(u.name)+' ('+esc(u.vid)+':'+esc(u.pid)+')</div><div class=meta>'+esc(u.status)+'</div></div>'+(u.matched?'<span class=\"badge b-xb\">Active</span>':'')+'</div>';}).join('');}"
"async function refresh(){"
"try{const r=await fetch('/api/state',{cache:'no-store'});if(r.ok){S=await r.json();render();}}catch(e){}"
"try{const r=await fetch('/api/log',{cache:'no-store'});if(r.ok){const el=$('log');const atBot=el.scrollTop+el.clientHeight>=el.scrollHeight-40;el.textContent=await r.text();if(atBot)el.scrollTop=el.scrollHeight;}}catch(e){}}"
"refresh();setInterval(refresh,1500);"
"</script></body></html>";

static uint64_t now_ms_u64(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

bool web_ui_local_ip(char out[16])
{
    struct sockaddr_in sin, me;
    socklen_t len = sizeof(me);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    bool ok = false;

    strcpy(out, "127.0.0.1");
    if (fd < 0)
        return false;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(9);
    sin.sin_addr.s_addr = inet_addr("192.0.2.1");
    if (connect(fd, (struct sockaddr *)&sin, sizeof(sin)) == 0 &&
        getsockname(fd, (struct sockaddr *)&me, &len) == 0 &&
        me.sin_addr.s_addr != 0) {
        if (inet_ntop(AF_INET, &me.sin_addr, out, 16))
            ok = true;
    }
    close(fd);
    return ok;
}

static void set_nonblock(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void send_all(int fd, const char *p, size_t n)
{
    uint64_t deadline = now_ms_u64() + 1000ULL;

    while (n > 0) {
        ssize_t k = send(fd, p, n, 0);
        if (k > 0) {
            p += (size_t)k;
            n -= (size_t)k;
        } else if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && now_ms_u64() < deadline) {
            usleep(1000);
        } else {
            return;
        }
    }
}

static void respond(int fd, int code, const char *type, const char *body, size_t len)
{
    const char *msg = code == 200 ? "OK" :
                      code == 400 ? "Bad Request" :
                      code == 403 ? "Forbidden" :
                      code == 404 ? "Not Found" :
                      code == 429 ? "Too Many Requests" : "Error";
    char head[256];
    int n = snprintf(head, sizeof(head),
                     "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
                     "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
                     "Connection: close\r\n\r\n",
                     code, msg, type, (unsigned)len);
    if (n > 0)
        send_all(fd, head, (size_t)n);
    if (body && len > 0)
        send_all(fd, body, len);
}

static void respond_json(int fd, int code, const char *json)
{
    respond(fd, code, "application/json", json, strlen(json));
}

static void respond_html(int fd)
{
    size_t len1 = sizeof(k_html_part1) - 1;
    size_t len2 = sizeof(k_html_part2) - 1;
    char head[256];
    int n = snprintf(head, sizeof(head),
                     "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                     "Content-Length: %u\r\nCache-Control: no-store\r\n"
                     "X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
                     (unsigned)(len1 + len2));
    if (n > 0)
        send_all(fd, head, (size_t)n);
    send_all(fd, k_html_part1, len1);
    send_all(fd, k_html_part2, len2);
}

static bool get_header(const char *req, const char *name, char *out, size_t max)
{
    size_t nl = strlen(name);
    const char *p = strstr(req, "\r\n");

    while (p && p[2] != '\r') {
        const char *line = p + 2;
        const char *end = strstr(line, "\r\n");
        if (!end)
            return false;
        if ((size_t)(end - line) > nl && line[nl] == ':' && strncasecmp(line, name, nl) == 0) {
            const char *v = line + nl + 1;
            size_t k = 0;
            while (*v == ' ')
                v++;
            while (v < end && k + 1 < max)
                out[k++] = *v++;
            out[k] = '\0';
            return true;
        }
        p = end;
    }
    return false;
}

static bool host_is_literal(const char *h)
{
    unsigned a, b, c, d;
    char tail;
    int n;

    if (strncmp(h, "localhost", 9) == 0 && (h[9] == '\0' || h[9] == ':'))
        return true;
    n = sscanf(h, "%3u.%3u.%3u.%3u%c", &a, &b, &c, &d, &tail);
    if (n == 4)
        return a < 256 && b < 256 && c < 256 && d < 256;
    return n == 5 && tail == ':' && a < 256 && b < 256 && c < 256 && d < 256;
}

static bool peer_is_local(const struct sockaddr_in *sin)
{
    uint32_t a = ntohl(sin->sin_addr.s_addr);
    return (a >> 24) == 127 || (a >> 24) == 10 || (a >> 20) == 0xAC1 ||
           (a >> 16) == 0xC0A8 || (a >> 16) == 0xA9FE;
}

static void json_escape(char *out, size_t max, const char *s)
{
    size_t n = 0;
    for (; s && *s && n + 1 < max; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 0x20 && c != '"' && c != '\\')
            out[n++] = (char)c;
    }
    out[n] = '\0';
}

static void fmt_addr(char out[18], const unsigned char a[6])
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
             a[5], a[4], a[3], a[2], a[1], a[0]);
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* URL-decode %3A into ':' and parse AA:BB:CC:DD:EE:FF (MSB first) to LSB-first bytes. */
static bool parse_addr_param(const char *s, unsigned char out[6])
{
    char dec[32];
    size_t di = 0;
    for (size_t i = 0; s[i] && di + 1 < sizeof(dec); i++) {
        if (s[i] == '%' && s[i + 1] && s[i + 2]) {
            int hi = hex_val(s[i + 1]);
            int lo = hex_val(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                dec[di++] = (char)((hi << 4) | lo);
                i += 2;
                continue;
            }
        }
        if (s[i] == '&')
            break;
        dec[di++] = s[i];
    }
    dec[di] = '\0';

    unsigned v[6];
    if (sscanf(dec, "%2x:%2x:%2x:%2x:%2x:%2x",
               &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6)
        return false;
    for (int i = 0; i < 6; i++)
        out[5 - i] = (unsigned char)v[i];
    return true;
}

static void api_state(int fd)
{
    static char out[16384];
    static const char *const bt_names[] = { "trying", "ok", "failed" };
    host_t *h = g_cfg.bt_host ? *g_cfg.bt_host : NULL;
    int bt_st = g_cfg.bt_state ? *g_cfg.bt_state : WEB_BT_FAILED;
    char bt_addr_s[18] = {0};
    char reason_esc[200];
    size_t n = 0;

    if (h) {
        unsigned char bd[6];
        host_bd_addr(h, bd);
        fmt_addr(bt_addr_s, bd);
    }
    json_escape(reason_esc, sizeof(reason_esc), g_cfg.bt_reason ? g_cfg.bt_reason : "");
    unsigned long uptime_s = (unsigned long)((now_ms_u64() - g_cfg.start_ms) / 1000ULL);
    int scan_left = h ? host_scanning_left(h) : 0;
    int pair_left = (h && scan_left == 0) ? host_pairing_left(h) : 0;

#define PUT(...) do { \
    int k_ = snprintf(out + n, sizeof(out) - n, __VA_ARGS__); \
    if (k_ > 0) n += (size_t)k_ < sizeof(out) - n ? (size_t)k_ : sizeof(out) - n - 1; \
} while (0)

    PUT("{\"version\":\"%s\",\"pid\":%d,\"uptimeSec\":%lu,"
        "\"hidOk\":%s,\"hidErrno\":%d,"
        "\"btState\":\"%s\",\"btReason\":\"%s\",\"btAddr\":\"%s\","
        "\"scanLeft\":%d,\"pairLeft\":%d,\"found\":[",
        g_cfg.version ? g_cfg.version : "0.0.0",
        g_cfg.pid, uptime_s,
        (g_cfg.hid_ok && *g_cfg.hid_ok) ? "true" : "false",
        g_cfg.hid_errno ? *g_cfg.hid_errno : 0,
        bt_names[bt_st >= 0 && bt_st <= 2 ? bt_st : 2],
        reason_esc, bt_addr_s, scan_left, pair_left);

    if (h) {
        int fc = host_found_count(h);
        int first = 1;
        for (int i = 0; i < fc; i++) {
            host_found_info f;
            if (!host_found_get(h, i, &f))
                break;
            char addr_s[18], name_esc[40];
            fmt_addr(addr_s, f.addr);
            json_escape(name_esc, sizeof(name_esc), f.name);
            PUT("%s{\"addr\":\"%s\",\"name\":\"%s\",\"le\":%s,\"rssi\":%d,"
                "\"isXbox\":%s,\"isGamepad\":%s,\"hasHid\":%s}",
                first ? "" : ",", addr_s, name_esc,
                f.le ? "true" : "false", (int)f.rssi,
                f.is_xbox ? "true" : "false",
                f.is_gamepad ? "true" : "false",
                f.has_hid ? "true" : "false");
            first = 0;
        }
    }

    PUT("],\"connected\":[");
    if (g_cfg.get_connected) {
        WebConnectedSlot slots[MAX_CONTROLLERS];
        int sc = g_cfg.get_connected(slots, MAX_CONTROLLERS);
        for (int i = 0; i < sc; i++) {
            char name_esc[72];
            json_escape(name_esc, sizeof(name_esc), slots[i].name);
            PUT("%s{\"slot\":%d,\"transport\":\"%s\",\"btSlot\":%d,\"name\":\"%s\","
                "\"addr\":\"%s\",\"vpadHandle\":%d,\"reports\":%u,\"battery\":%d,\"charging\":%s}",
                i == 0 ? "" : ",", slots[i].slot,
                slots[i].is_bt ? "BT" : "USB", slots[i].bt_slot, name_esc,
                slots[i].addr, (int)slots[i].vpad_handle, slots[i].reports,
                slots[i].battery, slots[i].charging ? "true" : "false");
        }
    }

    PUT("],\"paired\":[");
    if (h) {
        int pc = host_paired_count(h);
        int first = 1;
        for (int i = 0; i < pc; i++) {
            host_paired_info p;
            if (!host_paired_get(h, i, &p))
                break;
            char addr_s[18], name_esc[64];
            fmt_addr(addr_s, p.addr);
            json_escape(name_esc, sizeof(name_esc), pad_display_name(p.vid, p.pid, ""));
            PUT("%s{\"addr\":\"%s\",\"name\":\"%s\",\"vid\":\"%04x\",\"pid\":\"%04x\","
                "\"le\":%s,\"connected\":%s}",
                first ? "" : ",", addr_s, name_esc, p.vid, p.pid,
                p.le ? "true" : "false", p.connected ? "true" : "false");
            first = 0;
        }
    }

    PUT("],\"usb\":[");
    {
        const UsbScanEntry *entries = NULL;
        int uc = usb_get_inventory(&entries);
        for (int i = 0; i < uc; i++) {
            char st_esc[56];
            json_escape(st_esc, sizeof(st_esc), entries[i].status);
            PUT("%s{\"name\":\"%s\",\"vid\":\"%04x\",\"pid\":\"%04x\",\"status\":\"%s\",\"matched\":%s}",
                i == 0 ? "" : ",", entries[i].name,
                entries[i].vendor_id, entries[i].product_id,
                st_esc, entries[i].matched ? "true" : "false");
        }
    }
    PUT("]}");
#undef PUT

    respond(fd, 200, "application/json", out, n);
}

static void api_log(int fd)
{
    static char buf[16384];
    size_t n = debug_log_dump(buf, sizeof(buf));
    respond(fd, 200, "text/plain; charset=utf-8", buf, n);
}

static void handle_request(int fd, char *req)
{
    char method[8], path[256], host_hdr[64], custom[16];
    host_t *h = g_cfg.bt_host ? *g_cfg.bt_host : NULL;

    if (sscanf(req, "%7s %255s", method, path) != 2) {
        respond_json(fd, 400, "{\"error\":\"bad request\"}");
        return;
    }
    if (!get_header(req, "Host", host_hdr, sizeof(host_hdr)) || !host_is_literal(host_hdr)) {
        respond_json(fd, 400, "{\"error\":\"invalid host header\"}");
        return;
    }

    if (strcmp(method, "GET") == 0 &&
        (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0)) {
        respond_html(fd);
        return;
    }
    if (strncmp(path, "/api/", 5) != 0) {
        respond_json(fd, 404, "{\"error\":\"not found\"}");
        return;
    }

    if (strcmp(method, "POST") == 0 &&
        (!get_header(req, "X-XInputPS5", custom, sizeof(custom)) || strcmp(custom, "1") != 0)) {
        respond_json(fd, 403, "{\"error\":\"missing header\"}");
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/state") == 0) {
        api_state(fd);
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/log") == 0) {
        api_log(fd);
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/bt/scan") == 0) {
        if (!h) {
            respond_json(fd, 400, "{\"error\":\"Bluetooth chip is not ready\"}");
        } else {
            host_scan_start(h, 60);
            if (g_cfg.on_notify)
                g_cfg.on_notify("XInputPS5: Scanning for wireless Xbox controllers (60s)");
            respond_json(fd, 200, "{\"ok\":true}");
        }
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/bt/scan/stop") == 0) {
        if (h)
            host_scan_stop(h);
        respond_json(fd, 200, "{\"ok\":true}");
    } else if (strcmp(method, "POST") == 0 && strncmp(path, "/api/bt/connect?addr=", 21) == 0) {
        unsigned char a[6];
        if (!h) {
            respond_json(fd, 400, "{\"error\":\"Bluetooth chip is not ready\"}");
        } else if (!parse_addr_param(path + 21, a)) {
            respond_json(fd, 400, "{\"error\":\"Invalid Bluetooth address\"}");
        } else if (!host_connect_found(h, a)) {
            respond_json(fd, 404, "{\"error\":\"Controller not found or already connecting\"}");
        } else {
            char addr_s[18];
            fmt_addr(addr_s, a);
            debug_log_line("web: user pressed Connect for %s", addr_s);
            if (g_cfg.on_notify) {
                char msg[96];
                snprintf(msg, sizeof(msg), "XInputPS5: Connecting to %s...", addr_s);
                g_cfg.on_notify(msg);
            }
            respond_json(fd, 200, "{\"ok\":true}");
        }
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/bt/pair") == 0) {
        if (!h) {
            respond_json(fd, 400, "{\"error\":\"Bluetooth chip is not ready\"}");
        } else {
            host_pair(h, 60);
            if (g_cfg.on_notify)
                g_cfg.on_notify("XInputPS5: Auto-pairing active (60s)");
            respond_json(fd, 200, "{\"ok\":true}");
        }
    } else if (strcmp(method, "POST") == 0 && strncmp(path, "/api/bt/forget?addr=", 20) == 0) {
        unsigned char a[6];
        if (!h) {
            respond_json(fd, 400, "{\"error\":\"Bluetooth chip is not ready\"}");
        } else if (!parse_addr_param(path + 20, a)) {
            respond_json(fd, 400, "{\"error\":\"Invalid Bluetooth address\"}");
        } else if (!host_forget(h, a)) {
            respond_json(fd, 404, "{\"error\":\"Not paired\"}");
        } else {
            respond_json(fd, 200, "{\"ok\":true}");
        }
    } else if (strcmp(method, "POST") == 0 && strncmp(path, "/api/bt/disconnect?slot=", 24) == 0) {
        int s = atoi(path + 24);
        if (!h || !host_disconnect_slot(h, s))
            respond_json(fd, 404, "{\"error\":\"No BT controller in slot\"}");
        else
            respond_json(fd, 200, "{\"ok\":true}");
    } else if (strcmp(method, "POST") == 0 && strncmp(path, "/api/bt/rumble?slot=", 20) == 0) {
        int s = atoi(path + 20);
        if (!h || !host_rumble_pulse(h, s, 500))
            respond_json(fd, 404, "{\"error\":\"No pad or rumble unsupported\"}");
        else
            respond_json(fd, 200, "{\"ok\":true}");
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/bt/retry") == 0) {
        if (g_cfg.bt_retry)
            *g_cfg.bt_retry = true;
        respond_json(fd, 200, "{\"ok\":true}");
    } else if (strcmp(method, "POST") == 0 && strncmp(path, "/api/pad/ps?slot=", 17) == 0) {
        int s = atoi(path + 17);
        if (!g_cfg.press_ps || !g_cfg.press_ps(s))
            respond_json(fd, 404, "{\"error\":\"No controller in slot\"}");
        else
            respond_json(fd, 200, "{\"ok\":true}");
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/stop") == 0) {
        debug_log_line("web: stop requested");
        if (g_cfg.running)
            *g_cfg.running = false;
        respond_json(fd, 200, "{\"ok\":true}");
    } else {
        respond_json(fd, 404, "{\"error\":\"not found\"}");
    }
}

int web_ui_start(const WebUiConfig *cfg, int port)
{
    struct sockaddr_in sin;
    int one = 1;

    memset(g_clients, 0, sizeof(g_clients));
    for (int i = 0; i < WEB_CLIENTS; i++)
        g_clients[i].fd = -1;
    g_cfg = *cfg;

    g_listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (g_listen_fd < 0) {
        debug_log_line("web: socket() failed errno=%d", errno);
        return -1;
    }
    setsockopt(g_listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons((uint16_t)port);
    sin.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(g_listen_fd, (struct sockaddr *)&sin, sizeof(sin)) != 0 ||
        listen(g_listen_fd, 6) != 0) {
        int err = errno;
        debug_log_line("web: bind/listen port %d failed errno=%d", port, err);
        close(g_listen_fd);
        g_listen_fd = -1;
        errno = err;
        return -1;
    }
    set_nonblock(g_listen_fd);
    debug_log_line("web: listening on http://%s:%d/",
                   g_cfg.ip ? g_cfg.ip : "0.0.0.0", port);
    return 0;
}

void web_ui_poll(void)
{
    if (g_listen_fd < 0)
        return;

    uint64_t now = now_ms_u64();

    for (;;) {
        struct sockaddr_in peer;
        socklen_t plen = sizeof(peer);
        int fd = accept(g_listen_fd, (struct sockaddr *)&peer, &plen);
        if (fd < 0)
            break;
        if (plen < sizeof(peer) || !peer_is_local(&peer)) {
            close(fd);
            continue;
        }
#ifdef SO_NOSIGPIPE
        {
            int one = 1;
            setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
        }
#endif
        set_nonblock(fd);

        int slot = -1;
        for (int i = 0; i < WEB_CLIENTS; i++) {
            if (g_clients[i].fd < 0) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            respond_json(fd, 429, "{\"error\":\"busy\"}");
            close(fd);
            continue;
        }
        g_clients[slot].fd = fd;
        g_clients[slot].len = 0;
        g_clients[slot].start_ms = now;
    }

    for (int i = 0; i < WEB_CLIENTS; i++) {
        WebClient *c = &g_clients[i];
        if (c->fd < 0)
            continue;

        ssize_t k = recv(c->fd, c->buf + c->len, (size_t)(REQ_MAX - c->len), 0);
        if (k > 0)
            c->len += (int)k;
        c->buf[c->len] = '\0';

        bool complete = strstr(c->buf, "\r\n\r\n") != NULL;
        bool closed = (k == 0);
        bool failed = (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK);
        bool timed_out = (now - c->start_ms > REQ_TIMEOUT);

        if (complete) {
            handle_request(c->fd, c->buf);
            close(c->fd);
            c->fd = -1;
        } else if (closed || failed || timed_out || c->len >= REQ_MAX) {
            close(c->fd);
            c->fd = -1;
        }
    }
}

void web_ui_stop(void)
{
    for (int i = 0; i < WEB_CLIENTS; i++) {
        if (g_clients[i].fd >= 0) {
            close(g_clients[i].fd);
            g_clients[i].fd = -1;
        }
    }
    if (g_listen_fd >= 0) {
        close(g_listen_fd);
        g_listen_fd = -1;
    }
}
