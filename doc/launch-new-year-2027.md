# Mainnet launch: 1 January 2027, 00:00 UTC

This guide covers the public testnet that runs before the launch, the seed
nodes, how miners join, and the night of the launch.

Run one command at a time. The label in front of each step says where to type
it:

- **[Your computer]** the Ubuntu or WSL terminal on your own machine
- **[On the server]** a terminal connected to one of the seed servers

## 1. Times and settings

| Item | Mainnet | Testnet |
|---|---|---|
| Launch time | 1 January 2027, 00:00:00 UTC (1798761600) | 25 December 2026, 12:00:00 UTC (1798200000), already past |
| Can be mined | from the launch time | now |
| Start option | none | `-testnet` or `testnet=1` |
| Peer-to-peer port (public) | TCP 41410 | TCP 41420 |
| RPC port (127.0.0.1 only) | 7585 | 17585 |
| Address prefix | `qp1` | `tqp1` |
| Block 1 needs about | 1,200,000 hashes | 2,048 hashes |
| Genesis hash | `bf43476f...8c01967d` | `107b0cf5...e9af3a14` |
| Built-in seed addresses | 85.190.118.82, 85.190.124.73, 85.190.118.134 | the same three, port 41420 |

00:00 UTC is midnight in the United Kingdom on that date. Check the number
(Ubuntu/WSL):

    date -u -d @1798761600

The launch time is `QUIDPAY_MAIN_LAUNCH_TIME` in `src/kernel/chainparams.cpp`.
It is a consensus rule: every node and miner on mainnet must run binaries
built from the same commit. The same binaries serve both networks.

## 2. The fair launch rules in plain words

- **No coins before launch.** The first block (genesis) pays nobody. There is
  no premine, no founders' reward and no development tax.
- **Nobody can mine early.** A block is refused if its time is before the
  launch time. Nodes also refuse blocks dated more than two hours ahead of
  their own clock, so no node accepts block 1 earlier than two hours before
  the launch.
- **A harder start.** Block 1 needs about 1,200,000 hashes, roughly one
  minute for one fast desktop processor, not the easiest possible target. One
  machine cannot collect hundreds of blocks in the first minutes.
- **Quick adjustment on the first day.** Difficulty changes with every block.
  For the first 1,440 blocks (about one day) it looks at the last 8 blocks
  instead of the last 17, so it follows the miners who arrive more quickly.
- **Full reward from block 1.** 40 QPAY per block. There is no slow start in
  this release; the code for one is kept for tests only.
- **A reward that never ends.** 40, then 10, then 2.5 QPAY per block, then
  0.625 QPAY per block for good.
- **CPU mining.** yespower, on ordinary processors.

What the rules cannot prevent: someone who has the final programs can prepare
blocks in private with times at or after the launch time and publish them
when the launch time arrives. The harder start limits what that is worth.
Publish the final packages to everyone at the same moment, close to the
launch, for this reason.

## 3. What is still open

Launching on 1 January depends on these. They are conditions, not advice.

- [ ] The reviewer's approval of the aggregate signature proof (pull request
      of `research/signature-aggregation` into `launch/one-release`), with
      the launch gate of `doc/audit/REVIEW-PACK.md` section 9 met: the
      specialist's written opinion, the complete runs of the soundness kit,
      every GitHub build green.
- [ ] That pull request merged into `launch/one-release`.
- [ ] This branch (`launch/new-year-2027`) reviewed and merged after it. It
      adds the launch time, the testnet seed addresses and this guide; it
      changes no other rule.
- [ ] The release tag `v1.1.0` on the merged commit, and the packages built
      from the tag (section 9).
- [ ] The public testnet has run, and the list in `doc/testnet-2day.md`
      section 4 is ticked.

If the launch gate is not met in time, the choices in the review pack are to
move the date or to launch from the release branch without the proof. Both
need a new build from a new commit, because the launch time and the proof
rule are part of the consensus rules.

The proof rule is active from block one on testnet as well. A testnet node of
this branch does not follow a chain made by `launch/one-release` binaries.
Wipe older testnet data before starting (section 4, step 1).

## 4. Testnet seed node on Ubuntu

The kit in `contrib/seednode` installs the node with its own user, folder,
service and ports. It does not touch other services on the server, and it
stops before changing anything if port 41420 or 17585 is in use.

| Item | Value |
|---|---|
| User | `quidpay-testnet` |
| Folder | `/opt/quidpay-testnet` |
| Data | `/opt/quidpay-testnet/data` |
| Service | `quidpayd-testnet` |
| Log | `/opt/quidpay-testnet/data/testnet/debug.log` |

`PACKAGE.tar.gz` stands for the Linux package (section 9). `SERVER` stands
for the address of the server, `OTHER1` and `OTHER2` for the two other seed
servers.

1. **[On the server]** Only if an older testnet node is installed: remove it
   and its data.

       sudo bash seednode/uninstall.sh --testnet --purge

2. **[Your computer]** Copy the package:

       scp PACKAGE.tar.gz SHA256SUMS administrator@SERVER:

3. **[Your computer]** Copy the kit:

       scp -r contrib/seednode administrator@SERVER:

4. **[On the server]** Check the package. It must print `OK`:

       sha256sum --ignore-missing -c SHA256SUMS

5. **[On the server]** Install:

       sudo bash seednode/install.sh --testnet PACKAGE.tar.gz OTHER1 OTHER2

6. **[On the server]** Check:

       sudo bash seednode/status.sh --testnet

   The service is `active` and the chain is `test`.

7. **[On the server]** Check that the other services of the server still run:

       systemctl --failed

The kit writes these two files. They are shown here so the node can be set up
by hand if needed.

`/opt/quidpay-testnet/data/quidpay.conf`:

    server=1
    listen=1
    disablewallet=1
    maxconnections=256
    shrinkdebugfile=0
    testnet=1
    [test]
    port=41420
    rpcport=17585
    rpcbind=127.0.0.1
    rpcallowip=127.0.0.1
    addnode=OTHER1:41420
    addnode=OTHER2:41420

`/etc/systemd/system/quidpayd-testnet.service`:

    [Unit]
    Description=Quidpay seed node (test)
    After=network-online.target
    Wants=network-online.target

    [Service]
    Type=simple
    User=quidpay-testnet
    Group=quidpay-testnet
    ExecStart=/opt/quidpay-testnet/bin/quidpayd -datadir=/opt/quidpay-testnet/data -conf=/opt/quidpay-testnet/data/quidpay.conf -printtoconsole=0
    ExecStop=/opt/quidpay-testnet/bin/quidpay-cli -datadir=/opt/quidpay-testnet/data stop
    Restart=on-failure
    RestartSec=30
    TimeoutStartSec=infinity
    TimeoutStopSec=600
    LimitNOFILE=8192
    NoNewPrivileges=true
    PrivateTmp=true
    PrivateDevices=true
    ProtectSystem=strict
    ProtectHome=true
    ReadWritePaths=/opt/quidpay-testnet/data
    MemoryDenyWriteExecute=true

    [Install]
    WantedBy=multi-user.target

The kit adds further hardening lines; see `contrib/seednode/install.sh`.

If the provider has its own firewall (a cloud panel), open TCP 41420 there.
Do not open 17585.

## 5. Mainnet seed node on Ubuntu

The same kit without `--testnet`. A mainnet node and a testnet node can run
on the same server.

| Item | Value |
|---|---|
| User | `quidpay` |
| Folder | `/opt/quidpay` |
| Data | `/opt/quidpay/data` |
| Service | `quidpayd` |
| Log | `/opt/quidpay/data/debug.log` |

Install the mainnet seed nodes with the final package only (built from the
tag, section 9). A mainnet node installed before the launch waits at block 0;
that is expected.

1. **[Your computer]**

       scp PACKAGE.tar.gz SHA256SUMS administrator@SERVER:

2. **[Your computer]**

       scp -r contrib/seednode administrator@SERVER:

3. **[On the server]** It must print `OK`:

       sha256sum --ignore-missing -c SHA256SUMS

4. **[On the server]**

       sudo bash seednode/install.sh PACKAGE.tar.gz OTHER1 OTHER2

5. **[On the server]**

       sudo bash seednode/status.sh

   The service is `active`, the chain is `main`, `blocks` is 0 before the
   launch.

6. **[On the server]** Check the clock. `System clock synchronized` must say
   `yes`:

       timedatectl

`/opt/quidpay/data/quidpay.conf`:

    server=1
    listen=1
    disablewallet=1
    maxconnections=256
    shrinkdebugfile=0
    port=41410
    rpcport=7585
    rpcbind=127.0.0.1
    rpcallowip=127.0.0.1
    addnode=OTHER1:41410
    addnode=OTHER2:41410

`/etc/systemd/system/quidpayd.service` is the unit of section 4 with
`quidpay` for the user and group and `/opt/quidpay` for the folder.

Open TCP 41410 in the provider's firewall if there is one. Do not open 7585.

The built-in seed addresses are 85.190.118.82, 85.190.124.73 and
85.190.118.134. A new node finds the network by itself only if nodes answer
on port 41410 (mainnet) or 41420 (testnet) at those addresses. If other
servers are used, people must add `addnode=ADDRESS:41410` to their
`quidpay.conf`, or the list in `contrib/seeds/` must be changed and the
programs built again.

## 6. Testnet: mine and check

Follow `doc/testnet-2day.md` from section 3. In short, on **[Your computer]**:

1. Unpack the package:

       tar -xzf PACKAGE.tar.gz

2. Go into the folder (use the real name):

       cd PACKAGE

3. Start the node on testnet:

       bin/quidpayd -testnet -daemon

4. It must print 1 or more after a minute:

       bin/quidpay-cli -testnet getconnectioncount

5. Create a wallet:

       bin/quidpay-cli -testnet createwallet main

6. Take a new address:

       bin/quidpay-cli -testnet -rpcwallet=main getnewaddress

7. Mine one block to it (put the address in). Repeat, or use the helper as in
   `doc/testnet-2day.md`:

       bin/quidpay-cli -testnet generatetoaddress 1 "ADDRESS" 100000000

The testnet runs until the mainnet launch. Afterwards stop and wipe it as in
`doc/testnet-2day.md` section 5, or keep it running for later tests.

## 7. How miners join at launch

For everyone who mines, on their own computer. The steps for Windows and
macOS are on the mining page of the website; the Linux steps are:

1. **[Your computer]** Check the download. It must print `OK`:

       sha256sum --ignore-missing -c SHA256SUMS

2. **[Your computer]**

       tar -xzf PACKAGE.tar.gz

3. **[Your computer]** Go into the folder (use the real name):

       cd PACKAGE

4. **[Your computer]** Start the helper with the number of threads. It starts
   the node, creates the wallet `main` the first time and mines to addresses
   of that wallet:

       QPAY_SKIP_SYNC_CHECK=1 ./quidpay-mine.sh 4 main

   Before the launch time it prints "The network has not launched yet" and
   waits; mining starts by itself at the launch time. It can be started
   minutes or hours early. `QPAY_SKIP_SYNC_CHECK=1` is needed only until the
   chain has recent blocks; leave it out from the second day.

5. **[Your computer]** In a second terminal, protect the wallet with a
   password and make a backup before coins arrive:

       bin/quidpay-cli -rpcwallet=main encryptwallet "choose-a-long-password"

6. **[Your computer]**

       bin/quidpay-cli -rpcwallet=main backupwallet ~/quidpay-wallet-backup.dat

The computer's clock must be right. A miner whose clock is behind produces
blocks that are refused as `time-before-launch`; a clock that is far ahead
produces blocks other nodes refuse as too new. Rewards can be spent after 100
more blocks.

## 8. Launch night

All times UTC, 31 December 2026 unless stated.

Before:

- [ ] Every box in section 3 is ticked. If not, do not launch; move the date.
- [ ] The tag `v1.1.0` is built, `sha256sum -c SHA256SUMS` prints `OK` for
      every file, and `quidpayd -version` of the Linux package prints
      `v1.1.0`.
- [ ] 21:00. The three mainnet seed nodes are installed from the final
      package (section 5). Each shows `active`, chain `main`, blocks 0 and
      two connections.
- [ ] 21:00. `timedatectl` shows a synchronized clock on every server and on
      the computer that mines first.
- [ ] 21:00. The other services on the three servers run as before.
- [ ] A node with an empty data folder and no `addnode` connects to the seeds
      by itself (`quidpay-cli getconnectioncount` prints 1 or more).
- [ ] 22:00 at the earliest. Publish the release (GitHub, Releases, Edit,
      Publish) and the download page with `SHA256SUMS`. Not days earlier.
- [ ] 23:30. The first miner is started (section 7) and reports "The network
      has not launched yet".

At 00:00, 1 January 2027:

- [ ] Block 1 appears. Its time is 00:00:00 or later:

          quidpay-cli getblockheader "$(quidpay-cli getblockhash 1)"

- [ ] All three seed nodes show the same block count and the same hash:

          /opt/quidpay/cli getbestblockhash

- [ ] The reward of block 1 is 40 QPAY. This must print 4000000000:

          quidpay-cli getblockstats 1 '["subsidy"]'

After:

- [ ] 00:30. About 30 blocks, one about every minute, and `difficulty` in
      `quidpay-cli getmininginfo` moves with the miners.
- [ ] `systemctl show quidpayd --property=NRestarts` prints `NRestarts=0` on
      every server.
- [ ] Post the announcement, read against the wording rules of
      `doc/launch-checklist.md` section 8. "Independently audited" applies to
      version 1.0.0 only.
- [ ] Back up the wallet of the first miner and keep the copy offline.
- [ ] Keep the testnet seed nodes or remove them
      (`sudo bash seednode/uninstall.sh --testnet --purge`).

If something goes wrong at launch, do not change settings on the seed nodes
in a hurry. Note the time, the block height and the last lines of the log
(`sudo tail -n 50 /opt/quidpay/data/debug.log`), and stop the announcement
until the nodes agree again.

## 9. Packages

The Release workflow builds Linux x86_64, Linux aarch64, Windows x64, macOS
arm64 and macOS x86_64.

A trial build of a branch, with no release:

    gh workflow run release.yml --repo Veylorahlab/QQUID --ref launch/new-year-2027

The packages of a trial build are named `quidpay-dev-<commit>-<system>` and
are kept for 14 days as run artifacts. They are right for the testnet. For
mainnet use the packages of the tag, so that everyone has the same files:

    git tag -a v1.1.0 -m "Quidpay 1.1.0"

    git push origin v1.1.0

The tag creates a draft release with the packages and `SHA256SUMS`. The
packages are not code-signed; Windows and macOS show a warning the first time
the programs are opened.
