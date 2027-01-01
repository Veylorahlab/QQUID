# QuidPay hashrate dashboard and alerts

A small monitor for the pool server. Every 5 minutes it:

- asks the local node (`quidpayd`, RPC `http://127.0.0.1:7585`, login by the node's cookie
  `/opt/quidpay/data/.cookie`) for the chain tip and the network hashrate;
- reads the coinbase outputs that pay something (value > 0) of the last 1000 blocks and
  groups them by payout address. Blocks already read are kept, so a normal run reads only
  the new ones;
- works out each address's share of the **last 200** and the **last 1000** blocks;
- writes `hashrate-data/hashrate.json` into the website folder; the page
  `/hashrate.html` shows it;
- raises alerts.

Python 3 standard library only (3.8 or newer). Nothing to install with pip. The node, the
pool and the website service are not changed or restarted.

## What the public page shows, and what it does not

The page lists payout addresses **shortened** (`qp1pabcd…wxyz12`), each with its blocks,
its share and an estimate of its hashrate. Addresses that belong to the pool's wallet on
this node (asked with `getaddressinfo`, `ismine`) are shown as one line, "QuidPay pool".

It shows **nothing from your private labels file**: no names, and no grouping. If you mine
to five addresses of your own, the page shows five separate shortened addresses. Only your
alerts and your private report count them together. Bear in mind what that means: when
one person mines to several addresses, the public page shows less concentration than
there is. That is a choice; to show a group publicly, mine to one address.

Full addresses are public on the chain in any case; shortening them only keeps the page tidy.

## Install

On the pool server, as a user that can use `sudo`:

    git clone --depth 1 --branch ops/hashrate-dashboard https://github.com/Veylorahlab/qquid.git quidpay-hashrate
    cd quidpay-hashrate
    sudo sh install.sh --check      # shows what would happen, changes nothing
    sudo sh install.sh

`--check` verifies the files against `SHA256SUMS`, reads the node and builds the page in
memory. If it ends with `CHECK done. Nothing changed.`, the install will work.

The installer:

- puts the program in `/opt/quidpay/hashrate/`;
- writes `/etc/quidpay/hashrate.json` (settings), `/etc/quidpay/miner-labels.conf` (your
  private labels, root only, empty) and `/etc/quidpay/hashrate-telegram.json` (root only,
  empty), keeping any that exist;
- adds `hashrate.html`, `hashrate.css` and `js/hashrate.js` to the website folder
  `/opt/quidpay/website/public`, a "Hashrate" link to the menu of every page, and the page
  to `sitemap.xml`. Every file it changes is first copied to `<file>.before-hashrate-page`,
  and the commands to undo are printed;
- creates `hashrate-data/` in the website folder, owned by the monitor's user;
- installs and starts the timer `quidpay-hashrate.timer`.

The monitor runs as the user that owns the node's cookie (normally `quidpay`), the only
user besides root that can talk to the node. It can write in two places only: its own
state and log folders, and `hashrate-data/`.

If this server keeps things elsewhere, say so before the command:

    sudo QPAY_WEBROOT=/path/to/public QPAY_COOKIE=/path/to/.cookie sh install.sh --check

**After the website is deployed again** (its folder replaced), run `sudo sh install.sh`
again: it puts the page, the menu link and the data folder back.

## Your own addresses (private)

    sudo nano /etc/quidpay/miner-labels.conf

One line per address: `address = name`. Addresses with the same name are one miner for
your alerts and your report:

    qp1p...first... = owner
    qp1p...second... = owner

Keep the file owned by root, mode 600. It is handed to the monitor by systemd
(`LoadCredential`), so no other user needs to read it. It is never written into the
public file, and it must never go into a repository. Changes count from the next run.

See it all, with full addresses and your names:

    sudo python3 -I /opt/quidpay/hashrate/quidpay_hashrate.py --report

## Alerts

| Alert | When |
|---|---|
| Share | one unlabelled address, one labelled group, or the pool has more than `share_alert_percent` (40) of the last 200 blocks. Not raised while the chain has fewer than `min_blocks_for_share_alert` (100) blocks in the window |
| Reorg | a reorganisation replaced `reorg_alert_depth` (3) or more blocks. Shallower ones are only logged |
| Node down | the node does not answer, refuses the login, or is still starting |

Each alert goes to the journal and to `/var/log/quidpay-hashrate/alerts.log`. One that
lasts is repeated every `alert_cooldown_minutes` (360), and a "Cleared" line is sent when
it ends. Alerts about a labelled group carry your name for it; they go to you only, never
to the public page. The page shows a warning only for a single address or the pool.

While the node is down the page keeps its last figures and says they are old.

### Telegram (optional)

Put the bot token and chat id into `/etc/quidpay/hashrate-telegram.json` (root, mode 600):

    {"bot_token": "123456:ABC...", "chat_id": "123456789"}

systemd hands the file to the monitor; its user never reads the file itself, and the
token is never logged. Test it:

    sudo systemd-run --wait --pipe -p User=$(stat -c %U /opt/quidpay/data/.cookie) -p LogsDirectory=quidpay-hashrate -p LoadCredential=telegram:/etc/quidpay/hashrate-telegram.json python3 -I /opt/quidpay/hashrate/quidpay_hashrate.py --test-alert

(It runs as the monitor's own user, so that the alert log stays that user's.)

## Which peer brings new blocks first

    sudo python3 -I /opt/quidpay/hashrate/quidpay_hashrate.py --peers

Prints the node's peers (`getpeerinfo`): address, version, direction, the height each had
when it connected, and when each last handed this node a block it did not have yet, newest
first. Run it a few times as blocks arrive. The peer that keeps being newest is where
blocks reach this server from first: the miner itself, or the node nearest to it. It
shows the network address of that peer, not who is behind it, and a miner that connects
through another node shows as that node.

## Day to day

    systemctl list-timers quidpay-hashrate.timer
    journalctl -u quidpay-hashrate.service -n 50
    sudo tail -n 20 /var/log/quidpay-hashrate/alerts.log
    sudo systemctl start quidpay-hashrate.service        # run now
    sudo python3 -I /opt/quidpay/hashrate/quidpay_hashrate.py --check   # read the node, write nothing

Settings are in `/etc/quidpay/hashrate.json` (see `config.example.json`): the windows, the
limit, the pool wallet's name (`pool_wallet`, empty to switch the pool line off), the
number of rows on the page.

## Limits worth knowing

- A share is a share of **blocks found**, which follows hashrate only on average. Over 200
  blocks, luck moves a 40% miner by about 3.5 points either way; the 1000-block table is
  steadier.
- A pool pays many people from one address, and one person can use many addresses. The
  monitor cannot see either unless the pool is this server's own or you label the addresses.
- A reorganisation is seen only if it happens between two runs and within the last 1200
  blocks; the depth reported is the number of blocks replaced.
- The backups `*.before-hashrate-page` sit in the website folder and can be fetched by
  anyone who knows the name. They hold only the pages as they were.
- The first run reads 1000 blocks (about 2000 calls to the node) and can take a minute.

## Tests

    python3 -m unittest discover -s tests -v

33 tests: the monitor against a stand-in node (`tests/fake_node.py`: shares, labels, the
pool wallet, every alert, reorganisations, a node that is down, starting or refusing the
login, the command-line reports) and the page maker against a small copy of the site's layout.

## Remove

    sudo sh uninstall.sh

removes the timer and the program. Settings, your labels, the logs and the website page
stay; undo the page with the commands the installer printed.
