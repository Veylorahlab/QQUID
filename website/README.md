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

The site runs at https://quidpay.org. www.quidpay.org, quippay.org,
www.quippay.org, quippay.co.uk and www.quippay.co.uk all redirect there. Everything Quidpay installs lives in
`/opt/quidpay` and runs as its own `quidpay` user, so other programs on the
server are not touched.

1. Point DNS for quidpay.org, quippay.org and quippay.co.uk (`@` and `www`,
   A and AAAA records) at the website server.
2. Get the code onto the server, for example with `git clone`.
3. Build and start the node, giving the IP addresses of your other Quidpay
   servers: `sudo bash website/deploy/install-node.sh <other-server-ip> ...`
4. Install the website, nginx and certbot:
   `sudo bash website/deploy/install-website.sh`
5. Get the certificate:
   `sudo certbot certonly --webroot -w /var/www/html --cert-name quidpay.org -d quidpay.org -d www.quidpay.org -d quippay.org -d www.quippay.org -d quippay.co.uk -d www.quippay.co.uk`
6. Switch on HTTPS and the redirects:
   `sudo bash website/deploy/install-website.sh https`
7. Reload nginx after each certificate renewal:
   `echo 'deploy-hook = systemctl reload nginx' | sudo tee -a /etc/letsencrypt/cli.ini`

Check the node with `/opt/quidpay/cli getblockchaininfo`.

## Publish a release on the website

The home page has a download section that reads
`public/downloads/<version>/SHA256SUMS` and builds its table from it. Until
that file is on the server the section says the release is not published yet.
The packages are not kept in this repository.

1. Copy the release packages and their `SHA256SUMS` file into one folder on the
   server, for example `~/quidpay-release`.
2. Run:

   ```
   sudo bash ~/quidpay-src/website/deploy/publish-release.sh 1.1.0 ~/quidpay-release
   ```

The script checks every package against `SHA256SUMS`, then copies the files to
`/opt/quidpay/website/public/downloads/1.1.0/`. The page shows the table on the
next reload. For a later version, change `data-version` on the download section
in `public/index.html` and the file names in `public/mining.html`.

## Editing

The pages in `public/` are plain HTML that share one header and footer. If you
change the menu or footer, change it in every page. The whitepaper page and
`public/quidpay-whitepaper.pdf` come from `whitepaper/quidpay-whitepaper.md`;
update all three together.
