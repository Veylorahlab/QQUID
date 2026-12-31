# Installing the Quidpay pool on an Ubuntu 26.04 server

One command per step. Each step says where to type it:

- **Windows PowerShell** means PowerShell on your own PC.
- **The server** means the terminal you get after logging in to the server
  (part A). Everything from part B on is typed there, except one step in
  part J.

Nothing here is typed in Ubuntu/WSL on your PC.

Replace these words wherever they appear. Do not type the angle brackets.

| Placeholder | Replace with |
| --- | --- |
| `<SERVER_IP>` | The server's public IP address, as your hosting company shows it |
| `<YOUR_EMAIL>` | An email address of yours; Let's Encrypt writes to it before a certificate runs out |
| `<SERVER_LOGIN>` | The user name you log in to the server with |
| `<WALLET_PASSWORD>` | A long password you make up for the pool wallet. Write it on paper |
| `<PAYOUT_TEST_ADDRESS>` | A test network address (`tqp1…`) of your own, for the test in part K |

The guide is written for the name `pool.quidpay.org`. For another name, type
yours wherever `pool.quidpay.org` appears.

What you end up with: a Quidpay node, the pool server on port 3333, a pool
wallet that receives block rewards and pays miners, and the pool's web page at
`https://pool.quidpay.org`. The pool software is in
`contrib/pool`; how it works and what its limits are is in
[contrib/pool/README.md](../../contrib/pool/README.md).

**Before you start.** The pool software is new and has not been reviewed. Run
it on the test network first (part K), and do not open it to the public until
it has been reviewed. The server needs 2 processor cores, 4 GB of memory and
20 GB of free disk space, a 64-bit Intel or AMD processor (the download in
part C is for those), and a public IP address.

**One thing to do first, at the company where the domain is registered.** Add
this DNS record, and wait until it works before part H:

| Type | Name | Value |
| --- | --- | --- |
| A | `pool` | `<SERVER_IP>` |

If the server also has an IPv6 address, add an `AAAA` record for `pool` with
that address, or leave IPv6 out altogether. If the domain is behind a proxy
service such as Cloudflare, set this record to "DNS only": miners connect to
port 3333 directly, and a web proxy does not pass that on.

The steps install version 1.1.0 of the node. If the releases page shows a newer
version, use that number everywhere in part C.

## A. Log in

### 1. Open PowerShell — Windows PowerShell

Click Start, type `PowerShell`, press Enter.

### 2. Log in to the server — Windows PowerShell

```
ssh <SERVER_LOGIN>@<SERVER_IP>
```

Type the server password when asked. From now on you are typing on the server.

## B. Prepare the server

### 3. Update the package list — The server

```
sudo apt-get update
```

### 4. Install the tools the pool needs — The server

```
sudo apt-get install -y git cmake build-essential python3 curl ufw nginx certbot python3-certbot-nginx
```

### 5. Create the user that runs the node and the pool — The server

```
sudo useradd --system --create-home --home-dir /var/lib/quidpay --shell /usr/sbin/nologin quidpay
```

### 6. Create the folders — The server

```
sudo mkdir -p /opt/quidpay/pool /etc/quidpay /var/lib/quidpay/.quidpay /var/lib/quidpay/pool
```

### 7. Give the data folders to that user — The server

```
sudo chown -R quidpay:quidpay /var/lib/quidpay
```

### 8. Keep the data folders private — The server

```
sudo chmod 750 /var/lib/quidpay
```

## C. Install the node

### 9. Go to the download folder — The server

```
cd /tmp
```

### 10. Download the node — The server

```
curl -fLO "https://github.com/Veylorahlab/QQUID/releases/download/v1.1.0/quidpay-1.1.0-x86_64-pc-linux-gnu.tar.gz"
```

### 11. Download the checksums — The server

```
curl -fLO "https://github.com/Veylorahlab/QQUID/releases/download/v1.1.0/SHA256SUMS"
```

### 12. Check the download — The server

```
sha256sum --ignore-missing -c SHA256SUMS
```

It must print `OK`. If it does not, stop: delete the file and download it again.

### 13. Unpack it — The server

```
tar -xzf quidpay-1.1.0-x86_64-pc-linux-gnu.tar.gz
```

### 14. Put the programs in place — The server

```
sudo cp -r quidpay-1.1.0-x86_64-pc-linux-gnu/bin /opt/quidpay/
```

### 15. Check the node program — The server

```
/opt/quidpay/bin/quidpayd --version
```

It prints the version. It must be 1.1.0 or newer.

## D. Install the pool software

### 16. Download the source code — The server

```
sudo git clone --depth 1 --branch pool-update https://github.com/Veylorahlab/QQUID.git /opt/quidpay/src
```

The pool software is on the `pool-update` branch, which is the 1.1.0 release
plus the pool. Once it has been merged, use `--branch main` instead.

### 17. Prepare the build of the proof-of-work library — The server

```
sudo cmake -S /opt/quidpay/src/contrib/pool/pow -B /opt/quidpay/pool/build
```

### 18. Build it — The server

```
sudo cmake --build /opt/quidpay/pool/build
```

### 19. Put the library in place — The server

```
sudo cp /opt/quidpay/pool/build/libqpaypow.so /opt/quidpay/pool/libqpaypow.so
```

### 20. Run the pool's own checks — The server

```
python3 /opt/quidpay/src/contrib/pool/test_pool.py
```

The last line must be `all checks passed (no node)`.

## E. Configure and start the node

### 21. Install the node's settings — The server

```
sudo cp /opt/quidpay/src/contrib/pool/quidpay.conf.example /var/lib/quidpay/.quidpay/quidpay.conf
```

### 22. Give the settings file to the quidpay user — The server

```
sudo chown quidpay:quidpay /var/lib/quidpay/.quidpay/quidpay.conf
```

### 23. Install the node's service — The server

```
sudo cp /opt/quidpay/src/contrib/pool/systemd/quidpayd.service /etc/systemd/system/quidpayd.service
```

### 24. Tell the system about the new service — The server

```
sudo systemctl daemon-reload
```

### 25. Start the node, now and after every restart — The server

```
sudo systemctl enable --now quidpayd
```

### 26. Keep your own login allowed in the firewall — The server

```
sudo ufw allow OpenSSH
```

### 27. Open the node's port in the firewall — The server

```
sudo ufw allow 41410/tcp
```

### 28. Switch the firewall on — The server

```
sudo ufw enable
```

It asks whether to go on; type `y` and press Enter. If the firewall was
already on, it says so and nothing changes.

### 29. Watch the node catch up — The server

```
sudo -u quidpay /opt/quidpay/bin/quidpay-cli -datadir=/var/lib/quidpay/.quidpay getblockchaininfo
```

Repeat this command until `"initialblockdownload"` says `false` and `"blocks"`
equals `"headers"`. On a new chain that takes seconds. Before the network's
launch time there are no blocks; carry on with the next steps and the pool will
wait.

## F. Create the pool wallet

### 30. Create the wallet — The server

```
sudo -u quidpay /opt/quidpay/bin/quidpay-cli -datadir=/var/lib/quidpay/.quidpay -named createwallet wallet_name=pool load_on_startup=true
```

`load_on_startup=true` makes the node open this wallet again after every
restart. Creating it takes a few seconds.

### 31. Check that the wallet answers — The server

```
sudo -u quidpay /opt/quidpay/bin/quidpay-cli -datadir=/var/lib/quidpay/.quidpay -rpcwallet=pool getwalletinfo
```

It prints the wallet's details, with `"walletname": "pool"`.

### 32. Protect the wallet with a password — The server

Type a space before the command, so the password is not kept in the shell's
history.

```
 sudo -u quidpay /opt/quidpay/bin/quidpay-cli -datadir=/var/lib/quidpay/.quidpay -rpcwallet=pool encryptwallet "<WALLET_PASSWORD>"
```

Without this password the wallet cannot pay, and nobody can reset it.

### 33. Back up the wallet — The server

```
sudo -u quidpay /opt/quidpay/bin/quidpay-cli -datadir=/var/lib/quidpay/.quidpay -rpcwallet=pool backupwallet /var/lib/quidpay/pool-wallet-backup.dat
```

Copy that file off the server (part J) and keep it somewhere else. Make the
backup after the password step, not before.

## G. Configure and start the pool

### 34. Install the pool's settings — The server

```
sudo cp /opt/quidpay/src/contrib/pool/pool.conf.example /etc/quidpay/pool.conf
```

### 35. Look at the settings, and change the fee or minimum payout if you want — The server

```
sudo nano /etc/quidpay/pool.conf
```

The file explains every line. The defaults work as they are: 1% fee, payouts
from 1 QPAY, miners on port 3333, signature proofs off (`proved_blocks =
false`). Save with Ctrl+O, Enter, and leave with Ctrl+X.

### 36. Install the pool's service — The server

```
sudo cp /opt/quidpay/src/contrib/pool/systemd/quidpay-pool.service /etc/systemd/system/quidpay-pool.service
```

### 37. Install the payments service — The server

```
sudo cp /opt/quidpay/src/contrib/pool/systemd/quidpay-pool-pay.service /etc/systemd/system/quidpay-pool-pay.service
```

### 38. Tell the system about the new services — The server

```
sudo systemctl daemon-reload
```

### 39. Start the pool, now and after every restart — The server

```
sudo systemctl enable --now quidpay-pool
```

### 40. Read the pool's log — The server

```
sudo journalctl -u quidpay-pool -n 20 --no-pager
```

You should see `Block rewards go to qp1…`, `Miners connect to
stratum+tcp://0.0.0.0:3333` and `New work at height …`. Before the launch time
it says `No work from the node` and tries again every few seconds; that is
expected.

### 41. Open the miners' port in the firewall — The server

```
sudo ufw allow 3333/tcp
```

### 42. Look at the pool's figures — The server

```
curl -s http://127.0.0.1:8334/
```

It prints the number of miners, the pool's hash rate and the blocks found.

Miners can now connect to `stratum+tcp://pool.quidpay.org:3333` with their
`qp1…` address as the user name. The exact miner command is in
[contrib/pool/README.md](../../contrib/pool/README.md), "Miners", and on the
pool's web page once part H is done.

## H. The web page

The page shows the pool's figures, the miner command and, for any address, what
the pool has counted for it. Its files are in `contrib/pool/web`. nginx serves
them and passes `/api/` on to the pool's statistics port.

### 43. Check that the name points at this server — The server

```
getent hosts pool.quidpay.org
```

It must print `<SERVER_IP>`. If it prints nothing or another address, the DNS
record is not there yet: wait and repeat. Do not go on before it is right; the
certificate step fails without it.

### 44. Install the page's settings for nginx — The server

```
sudo cp /opt/quidpay/src/contrib/pool/nginx/pool.quidpay.org.conf /etc/nginx/sites-available/pool.quidpay.org.conf
```

### 45. Switch the page on — The server

```
sudo ln -s /etc/nginx/sites-available/pool.quidpay.org.conf /etc/nginx/sites-enabled/pool.quidpay.org.conf
```

### 46. Check nginx's settings — The server

```
sudo nginx -t
```

It must end with `test is successful`.

### 47. Load the settings — The server

```
sudo systemctl reload nginx
```

### 48. Open the web ports in the firewall — The server

```
sudo ufw allow 80,443/tcp
```

### 49. Get the certificate — The server

```
sudo certbot --nginx -d pool.quidpay.org --agree-tos -m <YOUR_EMAIL> --no-eff-email --redirect
```

certbot gets a Let's Encrypt certificate, puts it into nginx's settings and
sends visitors from `http://` to `https://`. It renews the certificate by
itself.

### 50. Check that renewal will work — The server

```
sudo certbot renew --dry-run
```

It must say that the simulated renewal succeeded.

### 51. Look at the page from the server — The server

```
curl -s https://pool.quidpay.org/api/stats
```

It prints the same figures as the step "Look at the pool's figures". Now open
`https://pool.quidpay.org` in a browser.

## I. Paying miners

Blocks are credited 101 blocks (about 1 hour 40 minutes) after they are found.
Payments are sent by hand, with the wallet unlocked only for that moment.

### 52. See what would be paid — The server

```
sudo -u quidpay python3 /opt/quidpay/src/contrib/pool/quidpay_pool.py pay /etc/quidpay/pool.conf --dry-run
```

It credits matured blocks and lists who would be paid. It sends nothing.

### 53. Unlock the wallet for five minutes — The server

Type a space before the command.

```
 sudo -u quidpay /opt/quidpay/bin/quidpay-cli -datadir=/var/lib/quidpay/.quidpay -rpcwallet=pool walletpassphrase "<WALLET_PASSWORD>" 300
```

### 54. Top up the wallet's ready addresses — The server

```
sudo -u quidpay /opt/quidpay/bin/quidpay-cli -datadir=/var/lib/quidpay/.quidpay -rpcwallet=pool keypoolrefill
```

A locked wallet can only hand out the reward addresses it has ready. This
makes the next ones.

### 55. Pay — The server

```
sudo -u quidpay python3 /opt/quidpay/src/contrib/pool/quidpay_pool.py pay /etc/quidpay/pool.conf
```

It prints each payment and its transaction id. If it says a payout "was
started and never finished", do not run it again: follow the message (check
the wallet's transactions, then `resolve`).

### 56. Lock the wallet again — The server

```
sudo -u quidpay /opt/quidpay/bin/quidpay-cli -datadir=/var/lib/quidpay/.quidpay -rpcwallet=pool walletlock
```

### 57. See blocks, balances and payments — The server

```
sudo -u quidpay python3 /opt/quidpay/src/contrib/pool/quidpay_pool.py status /etc/quidpay/pool.conf
```

Paying automatically is possible (`quidpay-pool-pay.timer` in
`contrib/pool/systemd` runs the "Pay" step every six hours), but only with a wallet
that is never locked, which means anyone who gets into the server can spend
from it. That is a decision for the pool's owner; it is not set up here.

## J. Backups

### 58. Put a copy of the backup in your own home folder — The server

```
sudo install -m 600 -o <SERVER_LOGIN> /var/lib/quidpay/pool-wallet-backup.dat /home/<SERVER_LOGIN>/pool-wallet-backup.dat
```

### 59. Copy it to your PC — Windows PowerShell

Open a second PowerShell window on your PC for this one.

```
scp <SERVER_LOGIN>@<SERVER_IP>:/home/<SERVER_LOGIN>/pool-wallet-backup.dat "$HOME\Documents\quidpay-pool-wallet-backup.dat"
```

### 60. Remove the copy from your home folder on the server — The server

```
rm /home/<SERVER_LOGIN>/pool-wallet-backup.dat
```

The pool's records (who is owed what) are in
`/var/lib/quidpay/pool/pool.sqlite3`. Back that file up as well, regularly.

## K. Trying it on the test network first

Do parts A to H with these differences, on a server that does not already run
the pool for the main network:

- "Install the node's settings": after copying the file, open it with
  `sudo nano /var/lib/quidpay/.quidpay/quidpay.conf`, add the line `testnet=1`
  at the top, and put the other lines under a line that says `[test]`.
- "Open the node's port in the firewall": the test network's port is `41420`.
- "Look at the settings": in `pool.conf` change `rpc_url` to
  `http://127.0.0.1:17585` and `rpc_cookie` to
  `/var/lib/quidpay/.quidpay/testnet/.cookie`.
- Every `quidpay-cli` command: add `-testnet` after `quidpay-cli`.
- Miners use `tqp1…` addresses.

To check the whole path with your own miner: mine to `<PAYOUT_TEST_ADDRESS>`
(a test network address of your own wallet) until the pool finds a block, wait
101 blocks, do part I, and see the coins arrive.

## L. Day to day

| | Command — The server |
| --- | --- |
| Pool log | `sudo journalctl -u quidpay-pool -n 50 --no-pager` |
| Restart the pool | `sudo systemctl restart quidpay-pool` |
| Stop the pool | `sudo systemctl stop quidpay-pool` |
| Node status | `sudo systemctl status quidpayd` |
| Stop the node (stop the pool first) | `sudo systemctl stop quidpayd` |
| Web server log | `sudo journalctl -u nginx -n 50 --no-pager` |
| Firewall rules | `sudo ufw status` |

Restarting the pool disconnects miners for a few seconds; their miners
reconnect by themselves. Shares, blocks and balances are kept in the database.

## What this guide does not do

- It does not encrypt the miners' connection: stratum on port 3333 is plain
  TCP, as miners expect. Only the web page has a certificate.
- It does not set up automatic payments (see the end of part I).
- It does not change anything else on the server. If the server already runs
  other services, check that ports 80, 443, 3333, 8334, 41410 and 7585 are free before
  starting the node: `sudo ss -ltnp` lists the ports in use.
