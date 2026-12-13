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

The site runs at https://quidpay.org. www.quidpay.org, quidpay.co.uk and
www.quidpay.co.uk all redirect there.

1. At each domain's registrar, add DNS records pointing to the server's
   public IP address: an `A` record for `@` and one for `www` (plus `AAAA`
   records if the server has an IPv6 address). Do this for quidpay.org and
   for quidpay.co.uk.
2. Install Node.js 18 or newer, nginx and certbot:
   `sudo apt install -y nodejs nginx certbot`
3. Create a user for the node and the site:
   `sudo adduser --disabled-password --gecos "" quidpay`
4. Install `quidpayd` and `quidpay-cli` in `/usr/local/bin` (see the mining guide).
5. Copy `deploy/quidpay.conf` to `/home/quidpay/.quidpay/quidpay.conf`.
6. Copy this `website` folder to `/opt/quidpay-website`.
7. Copy `deploy/quidpayd.service` and `deploy/quidpay-website.service` to
   `/etc/systemd/system/`, then run
   `sudo systemctl daemon-reload && sudo systemctl enable --now quidpayd quidpay-website`.
8. Copy `deploy/nginx-quidpay-first-run.conf` to
   `/etc/nginx/sites-available/quidpay`, link it with
   `sudo ln -s /etc/nginx/sites-available/quidpay /etc/nginx/sites-enabled/`,
   remove the default site with `sudo rm /etc/nginx/sites-enabled/default`,
   and run `sudo nginx -t && sudo systemctl reload nginx`.
9. Once the DNS records from step 1 work (check with `ping quidpay.org`),
   get the certificates:
   `sudo certbot certonly --webroot -w /var/www/html -d quidpay.org -d www.quidpay.org -d quidpay.co.uk -d www.quidpay.co.uk`
10. Copy `deploy/nginx-quidpay.conf` over `/etc/nginx/sites-available/quidpay`
    and run `sudo nginx -t && sudo systemctl reload nginx`.
11. Open https://quidpay.org, then https://quidpay.co.uk, which should land on
    quidpay.org.

Certbot renews the certificates by itself. To reload nginx after each renewal:
`echo 'deploy-hook = systemctl reload nginx' | sudo tee -a /etc/letsencrypt/cli.ini`

## Editing

The pages in `public/` are plain HTML that share one header and footer. If you
change the menu or footer, change it in every page. The whitepaper page and
`public/quidpay-whitepaper.pdf` come from `whitepaper/quidpay-whitepaper.md`;
update all three together.
