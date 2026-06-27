# Elect Exchange — Web Bridge

A zero-dependency web front end for the exchange. Browsers can't speak the
exchange's binary TCP protocol, so `web_bridge.py` sits in the middle: it serves
a web page and translates HTTP/JSON/CSV into the 48-byte `WireRequest` frames the
engine understands (and back).

```
  browser  ──HTTP/JSON──▶  web_bridge.py  ──binary TCP──▶  elect_gateway
   (form,                  (this folder)                   (the C++ engine)
    CSV upload)  ◀──JSON──                ◀──32/208-byte frames──
```

## Run it (three steps)

```bash
# 1. start the exchange (big credit limit so demo orders aren't credit-blocked)
./build/dev/bin/elect_gateway 9000 events 100000000000000

# 2. start the bridge (pure Python stdlib, no pip install)
python3 tools/web_bridge.py            # serves http://127.0.0.1:8080

# 3. open http://127.0.0.1:8080 in a browser
```

Arguments / env (all optional):

```bash
python3 tools/web_bridge.py [web_port] [ex_host] [ex_port]
WEB_PORT=8080  EX_HOST=127.0.0.1  EX_PORT=9000   # defaults
```

## What the page does

- **Place an order** — symbol, side, price, qty, time-in-force (GTC/IOC/FOK),
  client. Submitting shows the fill/reject result in the activity log.
- **Upload data** — paste rows or pick a `.csv` file; each row is fired at the
  exchange and you get a per-row accepted/rejected summary. Format:
  `symbol,side,price,qty[,tif][,client]` (header row + `#` comments optional).
  See `sample_orders.csv`.
- **Order book** — live top-5 depth per side, last trade, and VWAP, refreshed
  every couple of seconds.
- **Header** — a green/red dot for exchange reachability plus live shard stats.

## HTTP API (if you'd rather script it than click)

```bash
curl -X POST localhost:8080/api/order \
  -d '{"symbol":1,"side":"buy","price":1.05,"qty":50,"tif":"ioc","client":2}'

curl -X POST localhost:8080/api/upload --data-binary @tools/sample_orders.csv

curl "localhost:8080/api/book?symbol=1"
curl  localhost:8080/api/status
```

## Notes

- Price band of the demo server is `0.0001 .. 1.6383` (tick = 0.0001); prices
  outside it come back as `reject: price-out-of-band`.
- Order ids are auto-assigned by the bridge; clients are 1..16 (registered by the
  demo server).
- The bridge opens a short TCP connection per request and never subscribes, so it
  only ever reads deterministic fixed-size reply frames — no framing races.
