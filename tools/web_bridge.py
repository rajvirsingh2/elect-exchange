#!/usr/bin/env python3
"""
Elect Exchange - Web Bridge
===========================
A tiny, dependency-free HTTP server that puts a web UI in front of the
running `elect_gateway`. Browsers cannot speak the exchange's raw binary TCP
protocol, so this process translates:

    web form / CSV upload  <-->  48-byte WireRequest / 32-byte WireResponse

Run the exchange, then run this, then open the page:

    Terminal 1:  ./build/dev/bin/elect_gateway 9000 events 100000000000000
    Terminal 2:  python3 tools/web_bridge.py            # serves http://127.0.0.1:8080
    Browser:     http://127.0.0.1:8080

Config via env or argv:
    WEB_PORT (default 8080)   EX_HOST (default 127.0.0.1)   EX_PORT (default 9000)
    python3 tools/web_bridge.py [web_port] [ex_host] [ex_port]

Standard library only. Python 3.8+.
"""
import json, os, socket, struct, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

# ---- wire protocol (must match libs/gateway/include/exchange/gateway/protocol.hpp)
REQ_FMT  = "<HHIQQBBBBIqQ"      # WireRequest  : 48 bytes
RESP_FMT = "<HHIQQQ"           # WireResponse : 32 bytes
SNAP_FMT = "<HHHHIIqQQd" + "qQ" * 5 + "qQ" * 5   # BookSnapshot : 208 bytes
STAT_FMT = "<HHIQQQQQ"          # StatusResponse: 48 bytes
assert struct.calcsize(REQ_FMT) == 48
assert struct.calcsize(RESP_FMT) == 32
assert struct.calcsize(SNAP_FMT) == 208
assert struct.calcsize(STAT_FMT) == 48

MT_NEW, MT_CANCEL, MT_QUERY, MT_SUB, MT_STATUS = 1, 2, 3, 4, 5
TIF = {"gtc": 0, "ioc": 1, "fok": 2}
KSCALE = 10_000

STATUS_TEXT = {
    0:  "accepted",
    1:  "reject: invalid-quantity",
    2:  "reject: invalid-price",
    3:  "reject: order-too-large",
    4:  "reject: position-limit",
    5:  "reject: credit-limit",
    6:  "reject: too-many-open-orders",
    7:  "reject: unknown-account",
    20: "reject: price-out-of-band",
    21: "reject: duplicate-id",
    22: "reject: book-full",
    23: "reject: fill-or-kill (not fully fillable)",
    30: "reject: cancel-failed",
    40: "reject: unknown-message",
}

EX_HOST = os.environ.get("EX_HOST", "127.0.0.1")
EX_PORT = int(os.environ.get("EX_PORT", "9000"))
WEB_PORT = int(os.environ.get("WEB_PORT", "8080"))
if len(sys.argv) > 1: WEB_PORT = int(sys.argv[1])
if len(sys.argv) > 2: EX_HOST = sys.argv[2]
if len(sys.argv) > 3: EX_PORT = int(sys.argv[3])

_id_lock = threading.Lock()
_next_id = int(time.time()) % 1_000_000_000 * 1000   # unique-ish across restarts
def next_order_id():
    global _next_id
    with _id_lock:
        _next_id += 1
        return _next_id

def price_to_ticks(p):  return int(float(p) * KSCALE + (0.5 if float(p) >= 0 else -0.5))
def ticks_to_price(t):  return t / KSCALE

def _recvn(sock, n):
    buf = b""
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("exchange closed the connection")
        buf += chunk
    return buf

def _connect():
    s = socket.create_connection((EX_HOST, EX_PORT), timeout=5.0)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    return s

def pack_order(symbol, side, price, qty, tif, client, order_id):
    return struct.pack(REQ_FMT,
        MT_NEW, 1, int(symbol), int(order_id), int(client),
        int(side), 0, int(tif), 0, 0, price_to_ticks(price), int(qty))

def _send_order_on(sock, o):
    oid = o.get("orderId") or next_order_id()
    side = 0 if str(o["side"]).lower() in ("buy", "b", "0") else 1
    tif = TIF.get(str(o.get("tif", "gtc")).lower(), 0)
    client = int(o.get("client", 1))
    sock.sendall(pack_order(o["symbol"], side, o["price"], o["qty"], tif, client, oid))
    status, _r0, _r1, rid, filled, resting = struct.unpack(RESP_FMT, _recvn(sock, 32))
    return {
        "orderId": rid, "status": status,
        "statusText": STATUS_TEXT.get(status, f"status-{status}"),
        "accepted": status == 0, "filled": filled, "resting": resting,
        "symbol": int(o["symbol"]),
        "side": "buy" if side == 0 else "sell",
        "price": float(o["price"]), "qty": int(o["qty"]),
        "tif": str(o.get("tif", "gtc")).lower(), "client": client,
    }

def place_order(o):
    s = _connect()
    try:
        return _send_order_on(s, o)
    finally:
        s.close()

def place_many(orders):
    s = _connect()
    out = []
    try:
        for o in orders:
            try:
                out.append(_send_order_on(s, o))
            except Exception as e:
                out.append({"error": str(e), "symbol": o.get("symbol"),
                            "accepted": False})
    finally:
        s.close()
    return out

def query_book(symbol):
    s = _connect()
    try:
        s.sendall(struct.pack(REQ_FMT, MT_QUERY, 1, int(symbol), 0, 0, 0, 0, 0, 0, 0, 0, 0))
        raw = _recvn(s, 208)
    finally:
        s.close()
    f = struct.unpack(SNAP_FMT, raw)
    kind, nb, na, _r0, sym, _r1, lastT, lastQ, vol, vwap = f[:10]
    rest = f[10:]
    bids, asks = [], []
    for i in range(5):
        pt, q = rest[2*i], rest[2*i+1]
        if i < nb and q > 0: bids.append({"price": ticks_to_price(pt), "qty": q})
    for i in range(5):
        pt, q = rest[10 + 2*i], rest[10 + 2*i+1]
        if i < na and q > 0: asks.append({"price": ticks_to_price(pt), "qty": q})
    return {"symbol": sym, "bids": bids, "asks": asks,
            "last": {"price": ticks_to_price(lastT), "qty": lastQ} if lastQ else None,
            "vwap": vwap if vol else 0.0, "volume": vol}

def get_status():
    s = _connect()
    try:
        s.sendall(struct.pack(REQ_FMT, MT_STATUS, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0))
        raw = _recvn(s, 48)
    finally:
        s.close()
    kind, _r0, shards, up, recv, acc, rej, subs = struct.unpack(STAT_FMT, raw)
    return {"shards": shards, "uptimeSec": up, "ordersReceived": recv,
            "accepted": acc, "rejected": rej, "subscribers": subs}

def parse_csv(text):
    """Rows: symbol,side,price,qty[,tif][,client]. Header optional."""
    orders, errors = [], []
    for ln, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = [p.strip() for p in line.replace("\t", ",").split(",") if p.strip() != ""]
        if parts and parts[0].lower() in ("symbol", "sym"):
            continue   # header row
        if len(parts) < 4:
            errors.append({"line": ln, "error": "need at least symbol,side,price,qty", "raw": line})
            continue
        try:
            o = {"symbol": int(parts[0]), "side": parts[1], "price": float(parts[2]),
                 "qty": int(parts[3])}
            if len(parts) >= 5 and parts[4]: o["tif"] = parts[4]
            if len(parts) >= 6 and parts[5]: o["client"] = int(parts[5])
            orders.append(o)
        except Exception as e:
            errors.append({"line": ln, "error": str(e), "raw": line})
    return orders, errors

# ---------------------------------------------------------------- HTTP layer
class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a): pass   # quiet

    def _json(self, obj, code=200):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _html(self, body):
        b = body.encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def _body(self):
        n = int(self.headers.get("Content-Length", "0"))
        return self.rfile.read(n) if n else b""

    def do_GET(self):
        u = urlparse(self.path)
        try:
            if u.path in ("/", "/index.html"):
                return self._html(PAGE)
            if u.path == "/api/book":
                sym = int(parse_qs(u.query).get("symbol", ["1"])[0])
                return self._json(query_book(sym))
            if u.path == "/api/status":
                return self._json(get_status())
            if u.path == "/api/health":
                try:
                    _connect().close(); return self._json({"exchange": "up",
                        "host": EX_HOST, "port": EX_PORT})
                except Exception as e:
                    return self._json({"exchange": "down", "error": str(e)}, 200)
            return self._json({"error": "not found"}, 404)
        except Exception as e:
            return self._json({"error": str(e)}, 502)

    def do_POST(self):
        u = urlparse(self.path)
        try:
            if u.path == "/api/order":
                o = json.loads(self._body() or b"{}")
                return self._json(place_order(o))
            if u.path == "/api/upload":
                text = self._body().decode("utf-8", "replace")
                orders, errors = parse_csv(text)
                results = place_many(orders) if orders else []
                summary = {
                    "rows": len(orders) + len(errors),
                    "sent": len(results),
                    "accepted": sum(1 for r in results if r.get("accepted")),
                    "rejected": sum(1 for r in results if not r.get("accepted")),
                    "totalFilled": sum(r.get("filled", 0) for r in results),
                    "parseErrors": len(errors),
                }
                return self._json({"summary": summary, "results": results, "errors": errors})
            return self._json({"error": "not found"}, 404)
        except Exception as e:
            return self._json({"error": str(e)}, 502)

PAGE = r"""<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Elect Exchange</title>
<style>
:root{--bg:#0e1116;--panel:#161b22;--line:#222c38;--txt:#d7e0ea;--mut:#7d8da0;
--buy:#1f9d57;--sell:#d9434e;--acc:#2f81f7}
*{box-sizing:border-box} body{margin:0;background:var(--bg);color:var(--txt);
font:14px/1.45 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace}
header{padding:14px 20px;border-bottom:1px solid var(--line);display:flex;
align-items:center;gap:14px}
header h1{font-size:16px;margin:0;font-weight:600}
#dot{width:9px;height:9px;border-radius:50%;background:#555}
.wrap{display:grid;grid-template-columns:1fr 1fr;gap:16px;padding:16px;max-width:1100px}
@media(max-width:820px){.wrap{grid-template-columns:1fr}}
.card{background:var(--panel);border:1px solid var(--line);border-radius:8px;padding:14px}
.card h2{font-size:13px;margin:0 0 10px;color:var(--mut);text-transform:uppercase;
letter-spacing:.06em}
label{display:block;font-size:12px;color:var(--mut);margin:8px 0 3px}
input,select,textarea{width:100%;background:#0b0e13;border:1px solid var(--line);
color:var(--txt);border-radius:6px;padding:8px;font:inherit}
textarea{min-height:120px;resize:vertical}
.row{display:flex;gap:8px}.row>div{flex:1}
button{background:var(--acc);color:#fff;border:0;border-radius:6px;padding:9px 14px;
font:inherit;cursor:pointer;margin-top:10px}
button.sec{background:#26303c}
table{width:100%;border-collapse:collapse;font-size:13px}
th,td{padding:4px 8px;text-align:right}th{color:var(--mut);font-weight:500;
border-bottom:1px solid var(--line)}
.bid{color:var(--buy)}.ask{color:var(--sell)}
#log{max-height:230px;overflow:auto;font-size:12px}
#log div{padding:3px 0;border-bottom:1px solid #1a2230}
.ok{color:var(--buy)}.no{color:var(--sell)}
.muted{color:var(--mut)} .pill{font-size:11px;padding:1px 6px;border-radius:10px;
background:#26303c;color:var(--mut)}
small{color:var(--mut)}
</style></head><body>
<header>
  <h1>Elect&nbsp;Exchange</h1><span id="dot"></span><span id="hs" class="muted">checking…</span>
  <span style="flex:1"></span><span id="stat" class="muted"></span>
</header>
<div class="wrap">
  <div class="card">
    <h2>Place an order</h2>
    <div class="row">
      <div><label>Symbol</label><input id="sym" value="1"></div>
      <div><label>Side</label><select id="side"><option value="buy">buy</option>
        <option value="sell">sell</option></select></div>
    </div>
    <div class="row">
      <div><label>Price</label><input id="px" value="1.0500"></div>
      <div><label>Qty</label><input id="qty" value="50"></div>
    </div>
    <div class="row">
      <div><label>Time-in-force</label><select id="tif">
        <option value="gtc">GTC — rest remainder</option>
        <option value="ioc">IOC — cancel remainder</option>
        <option value="fok">FOK — all-or-nothing</option></select></div>
      <div><label>Client (1–16)</label><input id="cli" value="1"></div>
    </div>
    <button onclick="placeOne()">Submit order</button>
    <small> &nbsp;price band 0.0001 – 1.6383</small>
  </div>

  <div class="card">
    <h2>Order book — symbol <span id="bsym">1</span></h2>
    <table><thead><tr><th>Bid qty</th><th>Bid</th><th>Ask</th><th>Ask qty</th></tr></thead>
      <tbody id="book"></tbody></table>
    <div style="margin-top:8px" class="muted"><span id="bookmeta"></span></div>
  </div>

  <div class="card" style="grid-column:1/-1">
    <h2>Upload data (CSV / paste)</h2>
    <small>One order per line: <code>symbol,side,price,qty[,tif][,client]</code> &nbsp;·&nbsp;
       header row optional &nbsp;·&nbsp; <code>#</code> comments ignored</small>
    <textarea id="csv"># symbol,side,price,qty,tif,client
1,sell,1.0600,40,gtc,1
1,sell,1.0550,60,gtc,2
1,buy,1.0550,70,ioc,3
1,buy,1.0600,200,fok,4
2,buy,0.9900,100,gtc,1</textarea>
    <div class="row">
      <div><input type="file" id="file" accept=".csv,.txt"></div>
      <div style="flex:0 0 auto"><button onclick="upload()">Send batch</button>
        <button class="sec" onclick="document.getElementById('csv').value=''">Clear</button></div>
    </div>
    <div id="usum" class="muted" style="margin-top:8px"></div>
  </div>

  <div class="card" style="grid-column:1/-1">
    <h2>Activity</h2><div id="log"></div>
  </div>
</div>
<script>
const $=id=>document.getElementById(id);
function fmt(p){return Number(p).toFixed(4)}
function logLine(html){const d=document.createElement('div');d.innerHTML=html;
  $('log').prepend(d)}
function res2html(r){
  if(r.error) return `<span class="no">ERR</span> ${r.error}`;
  const c=r.accepted?'ok':'no';
  return `<span class="${c}">${r.statusText}</span> `+
    `<span class="muted">#${r.orderId}</span> ${r.side} ${r.qty}@${fmt(r.price)} `+
    `<span class="pill">${(r.tif||'gtc').toUpperCase()}</span> `+
    `filled ${r.filled}${r.resting?(' · resting '+r.resting):''}`;
}
async function placeOne(){
  const o={symbol:+$('sym').value, side:$('side').value, price:+$('px').value,
           qty:+$('qty').value, tif:$('tif').value, client:+$('cli').value};
  try{const r=await (await fetch('/api/order',{method:'POST',body:JSON.stringify(o)})).json();
    logLine(res2html(r)); refreshBook();}catch(e){logLine('<span class="no">ERR</span> '+e)}
}
$('file').addEventListener('change',async e=>{
  const f=e.target.files[0]; if(f) $('csv').value=await f.text();
});
async function upload(){
  const text=$('csv').value;
  try{
    const r=await (await fetch('/api/upload',{method:'POST',body:text})).json();
    const s=r.summary;
    $('usum').innerHTML=`sent <b>${s.sent}</b> · `+
      `<span class="ok">${s.accepted} accepted</span> · `+
      `<span class="no">${s.rejected} rejected</span> · `+
      `filled ${s.totalFilled}${s.parseErrors?(' · '+s.parseErrors+' parse errors'):''}`;
    (r.results||[]).forEach(x=>logLine(res2html(x)));
    (r.errors||[]).forEach(x=>logLine(`<span class="no">CSV line ${x.line}</span> ${x.error}`));
    refreshBook();
  }catch(e){logLine('<span class="no">ERR</span> '+e)}
}
async function refreshBook(){
  const sym=+$('sym').value; $('bsym').textContent=sym; $('bsym2')&&0;
  try{
    const b=await (await fetch('/api/book?symbol='+sym)).json();
    const rows=Math.max(b.bids.length,b.asks.length,1);
    let h='';
    for(let i=0;i<rows;i++){
      const bd=b.bids[i], ak=b.asks[i];
      h+=`<tr><td class="bid">${bd?bd.qty:''}</td><td class="bid">${bd?fmt(bd.price):''}</td>`+
         `<td class="ask">${ak?fmt(ak.price):''}</td><td class="ask">${ak?ak.qty:''}</td></tr>`;
    }
    $('book').innerHTML=h||'<tr><td colspan=4 class="muted">empty</td></tr>';
    $('bookmeta').textContent = b.last?`last ${fmt(b.last.price)} ×${b.last.qty} · vwap ${fmt(b.vwap)} · vol ${b.volume}`:'no trades yet';
  }catch(e){$('book').innerHTML='<tr><td colspan=4 class="no">'+e+'</td></tr>'}
}
async function health(){
  try{const h=await (await fetch('/api/health')).json();
    const up=h.exchange==='up';
    $('dot').style.background=up?'#1f9d57':'#d9434e';
    $('hs').textContent=up?('exchange '+h.host+':'+h.port):('exchange down — '+(h.error||''));
    if(up){const s=await (await fetch('/api/status')).json();
      $('stat').textContent=`${s.shards} shards · up ${s.uptimeSec}s · recv ${s.ordersReceived} · acc ${s.accepted} · rej ${s.rejected}`;}
  }catch(e){$('hs').textContent='bridge error'}
}
$('sym').addEventListener('change',refreshBook);
health(); refreshBook();
setInterval(()=>{health();refreshBook()}, 2000);
</script></body></html>"""

def main():
    print(f"Elect Exchange web bridge")
    print(f"  exchange : {EX_HOST}:{EX_PORT}")
    print(f"  web UI   : http://127.0.0.1:{WEB_PORT}")
    try:
        _connect().close(); print("  exchange : reachable ✓")
    except Exception as e:
        print(f"  exchange : NOT reachable yet ({e}) — start elect_gateway, the page will reconnect")
    ThreadingHTTPServer(("127.0.0.1", WEB_PORT), Handler).serve_forever()

if __name__ == "__main__":
    main()
