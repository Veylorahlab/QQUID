# Quidpay website

The public website for Quidpay (QPAY): home page with live network stats, a
block explorer, the mining guide, the whitepaper, news and help.

```
website/
  public/        the site itself (HTML, CSS, JavaScript, logo, whitepaper PDF)
  server/        explorer.js: serves the site and a read-only /api/ for live data
  whitepaper/    the whitepaper source (Markdown)
  deploy/        example nginx, systemd and node settings
```

## How the live data works

`server/explorer.js` is a small Node.js program with no dependencies. It reads
from a local `quidpayd` over JSON-RPC and offers these read-only endpoints:

| Path | What it returns |
| --- | --- |
| `/api/health` | Height, difficulty, hashrate, coins issued, current reward, next reward change, mempool, peers, sync state |
| `/api/blocks?limit=10&before=H` | Recent blocks (height, hash, time, transactions, weight, reward) |
| `/api/chart?n=120` | Block intervals and difficulty for the charts |
| `/api/block/<height or hash>` | One block with its transactions and miner payout |
| `/api/tx/<txid>` | One transaction with inputs, outputs and fee |
| `/api/search/<query>` | Block height, block hash or transaction id |

It only ever calls the RPC methods listed in `ALLOWED_RPC`, none of which touch
a wallet. Results are cached, and each visitor is limited to 120 API requests a
minute. The pages refresh the live figures every 10 seconds.

"Coins issued" is calculated from the emission schedule (40, 10 and 2.5 QPAY
per block, then 0.625 QPAY forever). It does not subtract the small amounts a
miner gives up when a block goes over the penalty-free size.

## Try it on your own computer

1. Start a node: `quidpayd -daemon -txindex=1`
2. From this folder run: `node server/explorer.js`
3. Open http://127.0.0.1:8090

Without a running node the site still loads and shows "Network offline".

## Put it on a server (Ubuntu)

1. Install Node.js 18 or newer and nginx: `sudo apt install -y nodejs nginx`
2. Create a user for the node and the site: `sudo adduser --disabled-password --gecos "" quidpay`
3. Install `quidpayd` and `quidpay-cli` in `/usr/local/bin` (see the mining guide).
4. Copy `deploy/quidpay.conf` to `/home/quidpay/.quidpay/quidpay.conf`.
5. Copy this `website` folder to `/opt/quidpay-website`.
6. Copy `deploy/quidpayd.service` and `deploy/quidpay-website.service` to
   `/etc/systemd/system/`, then run
   `sudo systemctl daemon-reload && sudo systemctl enable --now quidpayd quidpay-website`.
7. Copy `deploy/nginx-quidpay.conf` to `/etc/nginx/sites-available/quidpay`,
   replace `quidpay.example` with the real domain, link it into
   `/etc/nginx/sites-enabled/` and run `sudo nginx -t && sudo systemctl reload nginx`.
8. Add HTTPS: `sudo certbot --nginx -d yourdomain -d www.yourdomain`.

## Editing

The pages in `public/` are plain HTML that share one header and footer. If you
change the menu or footer, change it in every page. The whitepaper page and
`public/quidpay-whitepaper.pdf` come from `whitepaper/quidpay-whitepaper.md`;
update all three together.
