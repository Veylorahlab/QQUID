# Quidpay launch checklist

Work through the list from top to bottom. Each step says where it is done.
Nothing here changes the genesis block or the consensus rules.

Fixed facts used below:

| Item | Value |
|---|---|
| Peer-to-peer port (mainnet) | TCP 41410 |
| RPC port (mainnet, local only) | 7585 |
| Seed servers | 85.190.118.82, 85.190.124.73, 85.190.118.134 |
| Earliest date for installing on the seed servers | after Friday 18 December 2026 |

## 1. Code is ready

- [ ] The branch `release/v1-prep` is merged into `main` as one squashed pull
      request. (GitHub website)
- [ ] CI is green on `main`: every job of the CI workflow passed on the merge
      commit. (GitHub website, Actions tab)
- [ ] The gated wallet unit tests were run once by hand and reviewed
      (`QUIDPAY_RUN_WALLET_TESTS=1 build/bin/test_quidpay`). They are not part
      of a default CI run. (build machine)
- [ ] Ashar's audit sign-off is received in writing. Status today: pending.
      Do not tag before it arrives.
- [ ] `doc/release-notes.md` describes the release. (repository)
- [ ] The three seed servers are listed in `contrib/seeds/nodes_main.txt` and
      `src/chainparamsseeds.h` (the "Add the mainnet seed nodes" commit). Drop
      that commit if the servers change. (repository)

## 2. Trial run of the release build

- [ ] Run the Release workflow by hand once, without a tag: Actions tab,
      "Release", "Run workflow", branch `main`. (GitHub website)
- [ ] Every required job finished: Linux x86_64, Windows x64, macOS arm64.
      Linux aarch64 and macOS x86_64 are optional and may fail without
      blocking a release.
- [ ] Download the Linux package from the run and check that
      `quidpayd -version` prints the expected version. (your computer)

A trial run creates no release. Its packages are deleted after 14 days.

## 3. Tag the release

Run one command at a time, on your computer, in the folder of the repository.

1. Get the newest `main` (Ubuntu/WSL):

       git checkout main

2. (Ubuntu/WSL)

       git pull

3. Create the tag (Ubuntu/WSL):

       git tag -a v1.0.0 -m "Quidpay 1.0.0"

4. Push the tag (Ubuntu/WSL):

       git push origin v1.0.0

- [ ] The Release workflow started for the tag and finished. (GitHub website)
- [ ] A draft release "Quidpay 1.0.0" exists with the packages and
      `SHA256SUMS`. (GitHub website, Releases)

## 4. Check the packages

On your computer (Ubuntu/WSL), in an empty folder, one command at a time:

1. Download every file of the draft release:

       gh release download v1.0.0 --repo Veylorahlab/QQUID

2. Check them. Every line must end in `OK`:

       sha256sum -c SHA256SUMS

- [ ] All files are `OK`.
- [ ] The Linux `quidpayd -version` and the Windows `quidpay-qt.exe` start.
- [ ] Publish the draft release. (GitHub website, Releases, Edit, Publish)
- [ ] Publish the release binaries at, or just before, the announced launch
      time, not days earlier. Anyone who has the final binaries could start
      mining in private, so everyone should get them at the same moment.
- [ ] `QUIDPAY_MAIN_LAUNCH_TIME` in `src/kernel/chainparams.cpp` was set to the
      announced launch time before the tag was created; the placeholder
      (2100-01-01) is gone.

The packages are not code-signed. Windows and macOS show a warning the first
time the programs are opened. Say so on the download page.

## 5. Seed nodes (after 18 December 2026)

Do this on each of the three servers, one server at a time. The steps are in
[contrib/seednode/README.md](/contrib/seednode/README.md). In step 6 of that
file, give each server the other two addresses:

| Server | Install command ends with |
|---|---|
| 85.190.118.82 | `85.190.124.73 85.190.118.134` |
| 85.190.124.73 | `85.190.118.82 85.190.118.134` |
| 85.190.118.134 | `85.190.118.82 85.190.124.73` |

- [ ] The install script reported that ports 41410 and 7585 were free. If it
      stops because a port is taken, do not force it; find out what uses the
      port first.
- [ ] `sudo bash seednode/status.sh` shows the service as `active` on all
      three servers.
- [ ] Each server shows two connections once all three are installed.
- [ ] The other services on each server still run as before.

## 6. First blocks

The chain starts at the genesis block. Until a recent block exists, every
node reports that it is still syncing, and the mining helper refuses to
start. The first miner therefore sets `QPAY_SKIP_SYNC_CHECK=1` once.

On the computer that mines first (not a seed server; the seed nodes have no
wallet), one command at a time:

1. Start the node (Ubuntu/WSL):

       quidpayd -daemon

2. Create the wallet (Ubuntu/WSL):

       quidpay-cli createwallet main

3. Protect it with a password (Ubuntu/WSL):

       quidpay-cli -rpcwallet=main encryptwallet "choose-a-long-password"

4. Back it up (Ubuntu/WSL):

       quidpay-cli -rpcwallet=main backupwallet ~/quidpay-wallet-backup.dat

5. Check that the node sees the seed nodes (Ubuntu/WSL). It must print 1 or
   more:

       quidpay-cli getconnectioncount

6. Start mining for the first time (Ubuntu/WSL):

       QPAY_SKIP_SYNC_CHECK=1 ./quidpay-mine.sh 4 main

- [ ] Block 1 was found and all three seed nodes show the same block count
      (`sudo bash seednode/status.sh` on each server).
- [ ] After that, start the helper without `QPAY_SKIP_SYNC_CHECK`.

## 7. Website and explorer

- [ ] The server that runs the website has `txindex=1` in
      `/opt/quidpay/data/quidpay.conf` and the node was restarted. (server)
- [ ] The website is installed with `website/deploy/install-website.sh`.
      (server)
- [ ] The explorer shows the newest block and the mining guide links to the
      published release. (browser)
- [ ] The download page gives the `SHA256SUMS` check and says the packages
      are unsigned.

## 8. Announcement

Wording rules:

- Say "designed to resist known quantum attacks". Never "quantum-proof",
  "quantum-safe" or "unbreakable".
- Say "independently audited by Ashar Iqbal, Independent Blockchain Security
  Auditor", and link to the report once it is published.
- No price, return, profit or investment statements, and no listing promises.
- Quidpay is a public ledger. Do not call it private or anonymous.
- State the facts: CPU mining (yespower), no premine, where to download, how
  to check the download, where the source code is.

Draft:

> Quidpay mainnet is live. Quidpay is a CPU-mined, peer-to-peer currency
> designed to resist known quantum attacks from its first block, with no
> premine. Downloads, checksums and the mining guide are at
> https://quidpay.org. The source code is at
> https://github.com/Veylorahlab/QQUID. Independently audited by Ashar Iqbal,
> Independent Blockchain Security Auditor.

- [ ] The announcement was read against the rules above before posting.

## 9. After launch

- [ ] Watch the three seed nodes for a week: `sudo bash seednode/status.sh`.
- [ ] Keep the wallet backup of the first miner offline.
- [ ] Report problems at https://github.com/Veylorahlab/QQUID/issues.
