# Two-day public testnet

A rehearsal of the mainnet launch on the Quidpay testnet. Testnet has the same
launch rules as mainnet (launch time, starting difficulty, short
early averaging window, per-block difficulty adjustment). Two things differ on
purpose: block 1 needs about 2,048 hashes instead of about 1,200,000, because
few machines will mine it, and addresses start with `tqp1` instead of `qp1`.
Testnet coins have no value.

Run one command at a time. The label in front of each step says where to type
it:

- **[Your computer]** the Ubuntu or WSL terminal on your own machine
- **[On server .82]**, **[On server .73]**, **[On server .134]** a terminal
  connected to 85.190.118.82, 85.190.124.73 or 85.190.118.134

| Item | Value |
|---|---|
| Peer-to-peer port | TCP 41420 (opened by the kit if `ufw` is active) |
| RPC port | 17585, on 127.0.0.1 only |
| Folder on the servers | `/opt/quidpay-testnet` |
| Service on the servers | `quidpayd-testnet` |

The testnet node does not touch a mainnet Quidpay node (41410, 7585) or the
other services on these servers. The install script stops without changing
anything if port 41420 or 17585 is already in use.

## 1. Set the testnet launch time and build

The launch time is a constant in the source code. Everyone on the testnet must
run binaries built from the same commit.

The first run's time is already set on the release branch, so go to step 5. For
another run, set a new time first (steps 1 to 4).

1. **[Your computer]** Open `src/kernel/chainparams.cpp` and set
   `QUIDPAY_TEST_LAUNCH_TIME` to the start time in seconds since 1970 (UTC).
   This prints the value for a start one hour from now:

       date -u -d "+1 hour" +%s

2. **[Your computer]** Make a branch of its own for the change:

       git checkout -b testnet/run-2

3. **[Your computer]**

       git commit -am "Set the testnet launch time"

4. **[Your computer]**

       git push origin testnet/run-2

5. **[Your computer]** Start the build on the right branch. It creates no
   release:

       gh workflow run release.yml --repo Veylorahlab/QQUID --ref launch/new-year-2027

6. **[Your computer]** Wait until the run has finished, then note its number:

       gh run list --repo Veylorahlab/QQUID --workflow release.yml --limit 1

7. **[Your computer]** Download the Linux package of that run (replace RUN_ID):

       gh run download RUN_ID --repo Veylorahlab/QQUID --name package-x86_64-pc-linux-gnu

The same binaries serve mainnet and testnet; `-testnet` (or `testnet=1` in
`quidpay.conf`) selects the network when the node starts. The package is named
`quidpay-dev-<commit>-x86_64-pc-linux-gnu.tar.gz`. The steps below call it
`PACKAGE.tar.gz`; use the real name.

## 2. Install the three seed nodes

Copy the package and the kit to each server, then install. Repeat for each
server with its own address.

1. **[Your computer]** Copy the package to the first server:

       scp PACKAGE.tar.gz administrator@85.190.118.82:

2. **[Your computer]** Copy the kit:

       scp -r contrib/seednode administrator@85.190.118.82:

3. **[On server .82]** Install, naming the other two servers:

       sudo bash seednode/install.sh --testnet PACKAGE.tar.gz 85.190.124.73 85.190.118.134

4. **[Your computer]**

       scp PACKAGE.tar.gz administrator@85.190.124.73:

5. **[Your computer]**

       scp -r contrib/seednode administrator@85.190.124.73:

6. **[On server .73]**

       sudo bash seednode/install.sh --testnet PACKAGE.tar.gz 85.190.118.82 85.190.118.134

7. **[Your computer]**

       scp PACKAGE.tar.gz administrator@85.190.118.134:

8. **[Your computer]**

       scp -r contrib/seednode administrator@85.190.118.134:

9. **[On server .134]**

       sudo bash seednode/install.sh --testnet PACKAGE.tar.gz 85.190.118.82 85.190.124.73

10. **[On server .82]** Check the node (repeat on .73 and .134):

        sudo bash seednode/status.sh --testnet

    The service is `active`, the chain is `test`, `blocks` is 0, and once all
    three are installed each shows two connections.

## 3. Mine

The seed nodes have no wallet, so mine from your own computer.

1. **[Your computer]** Unpack the package:

       tar -xzf PACKAGE.tar.gz

2. **[Your computer]** Install the programs (use the real folder name):

       sudo install -m 755 PACKAGE/bin/quidpay* /usr/local/bin/

3. **[Your computer]** Make testnet the network for this user:

       mkdir -p ~/.quidpay

4. **[Your computer]**

       echo "testnet=1" >> ~/.quidpay/quidpay.conf

5. **[Your computer]** Start the node:

       quidpayd -daemon

6. **[Your computer]** It must print 1 or more after a few seconds:

       quidpay-cli getconnectioncount

7. **[Your computer]** Create a wallet:

       quidpay-cli createwallet main

8. **[Your computer]** Fetch the miner helper:

       cp website/public/downloads/quidpay-mine.sh .

9. **[Your computer]** Start mining with 2 threads. Before the launch time the
   helper reports `time-before-launch`; that is the rule working. Start it
   again at the launch time:

       QPAY_SKIP_SYNC_CHECK=1 ./quidpay-mine.sh 2 main

   Leave `QPAY_SKIP_SYNC_CHECK=1` out once the chain has recent blocks. Stop
   with Ctrl+C.

## 4. What to check over the two days

Tick each item. All commands are typed on **[Your computer]** unless a server
is named.

- [ ] **No block before the launch time.** Before the launch time
      `quidpay-cli getblockcount` stays 0 on every node.
- [ ] **Blocks about every 60 seconds** once mining has settled:

          quidpay-cli getchaintxstats 60

      `window_interval` divided by 60 should be near 60.
- [ ] **Full reward from block 1.** For block 100 this must print 4000000000:

          quidpay-cli getblockstats 100 '["subsidy"]'

- [ ] **Difficulty reacts.** Start with 1 thread, later use 4, later stop a
      miner. `difficulty` rises and falls within some tens of blocks:

          quidpay-cli getmininginfo

- [ ] **Seeds connect.** Start a node with an empty data folder and no
      `addnode`; it finds peers by itself within a minute:

          quidpay-cli getpeerinfo

- [ ] **Nodes agree.** The same height and block hash everywhere:

          quidpay-cli getbestblockhash

      **[On server .82]**

          /opt/quidpay-testnet/cli getbestblockhash

- [ ] **No crashes or restarts.** **[On server .82]** (and .73, .134):

          systemctl show quidpayd-testnet --property=NRestarts

      It must print `NRestarts=0`.
- [ ] **Payments between two wallets.** Rewards can be spent after 100 more
      blocks.

          quidpay-cli createwallet second

          quidpay-cli -rpcwallet=second getnewaddress

          quidpay-cli -rpcwallet=main sendtoaddress "ADDRESS_FROM_SECOND" 1

      The payment shows in `quidpay-cli getmempoolinfo` and confirms in the
      next block.
- [ ] **Encrypted connections only.** Every peer shows `v2`:

          quidpay-cli getpeerinfo | grep transport_protocol_type

- [ ] **ML-DSA-65 spend.** New addresses use ML-DSA-65, so the payment above
      already is one once `second` sends coins back:

          quidpay-cli -rpcwallet=main getnewaddress

          quidpay-cli -rpcwallet=second sendtoaddress "ADDRESS_FROM_MAIN" 0.5

- [ ] **ML-DSA-87 spend, for large amounts.** The same with an ML-DSA-87
      address:

          quidpay-cli -rpcwallet=second getnewaddress "" "bech32pq" "ml-dsa-87"

          quidpay-cli -rpcwallet=main sendtoaddress "MLDSA87_ADDRESS" 1

- [ ] **Vault spend (both keys must sign).** Pay to a vault address, then spend
      the whole balance after a block:

          quidpay-cli -rpcwallet=second getnewvaultaddress

          quidpay-cli -rpcwallet=main sendtoaddress "VAULT_ADDRESS" 1

- [ ] **Spend with the recovery keys.** Restart the node with the emergency
      option, make a payment, then restart it without the option:

          quidpay-cli stop

          quidpayd -daemon -spendwithrecoverykeys

          quidpay-cli loadwallet main

          quidpay-cli -rpcwallet=main sendtoaddress "ADDRESS_FROM_SECOND" 1

- [ ] **Address-reuse warning.** Pay the same address twice. The second payment
      must come with a warning:

          quidpay-cli -rpcwallet=main -named sendtoaddress address="ADDRESS_FROM_SECOND" amount=1 verbose=true

- [ ] **Scheme choice in the graphical wallet.** In `quidpay-qt -testnet`, the
      Receive tab offers "Everyday (ML-DSA-65)", "Large amounts (ML-DSA-87)",
      "Long-term savings (SLH-DSA)" in three strengths, and
      "Vault: both must sign". Create one address of each and pay to it.
- [ ] **Backup covers every scheme.** A backup made at any time, even before
      the other schemes were used, restores all coins. Make a backup, restore
      it under another name and check the balance is the same:

          quidpay-cli -rpcwallet=second backupwallet ~/second-testnet.bak

          quidpay-cli restorewallet second-copy ~/second-testnet.bak

          quidpay-cli -rpcwallet=second-copy getbalance

- [ ] **SLH-DSA spend.** Make an SLH-DSA address, pay to it, then pay from the
      wallet until that coin is spent (send the whole balance to be sure):

          quidpay-cli -rpcwallet=second getnewaddress "" "bech32pq" "slh-dsa-128s"

          quidpay-cli -rpcwallet=main sendtoaddress "SLH_ADDRESS" 1

          quidpay-cli -rpcwallet=second sendall '["ADDRESS_FROM_MAIN"]'

- [ ] **1-of-3 multisig spend.** Take the key of three new addresses of `main`:

          quidpay-cli -rpcwallet=main getaddressinfo "$(quidpay-cli -rpcwallet=main getnewaddress)"

      In the output, the key is the first long hex string inside
      `multi(1,...)` of `desc`, between the first and the second comma and
      without the part in square brackets. Do this three times, then build the multisig address:

          quidpay-cli createmultisig 1 '["KEY1","KEY2","KEY3"]' "bech32pq"

      Note its `address` and `descriptor`. Watch it in a wallet without keys:

          quidpay-cli createwallet watch true true

          quidpay-cli -rpcwallet=watch importdescriptors '[{"desc":"DESCRIPTOR","timestamp":"now"}]'

      Pay to it and wait for a block:

          quidpay-cli -rpcwallet=main sendtoaddress "MULTISIG_ADDRESS" 2

      Spend from it: the watching wallet builds the payment, `main` signs with
      one of the three keys:

          quidpay-cli -rpcwallet=watch walletcreatefundedpsbt '[]' '[{"ADDRESS_FROM_SECOND":1}]' 0 '{"changeAddress":"MULTISIG_ADDRESS"}'

          quidpay-cli -rpcwallet=main walletprocesspsbt "PSBT"

      The result says `"complete": true` and contains `hex`:

          quidpay-cli sendrawtransaction "HEX"

- [ ] **Mempool under load.** Send a few dozen payments in a row and check that
      all confirm and no node falls behind.
- [ ] **Restart safety.** **[On server .73]** restart the node and check that it
      catches up:

          sudo systemctl restart quidpayd-testnet

Write down anything unexpected with the time, the block height and the last
lines of the log (**[On server .82]**
`sudo tail -n 50 /opt/quidpay-testnet/data/testnet/debug.log`).

## 5. Stop and wipe the testnet

1. **[Your computer]** Stop your node:

       quidpay-cli stop

2. **[Your computer]** Delete the testnet data and wallets (testnet coins have
   no value):

       rm -rf ~/.quidpay/testnet

3. **[Your computer]** Take testnet out of the settings, so the node uses
   mainnet next time:

       sed -i '/^testnet=1$/d' ~/.quidpay/quidpay.conf

4. **[On server .82]** Remove the testnet node and its data:

       sudo bash seednode/uninstall.sh --testnet --purge

5. **[On server .73]**

       sudo bash seednode/uninstall.sh --testnet --purge

6. **[On server .134]**

       sudo bash seednode/uninstall.sh --testnet --purge

A second run needs a new launch time: repeat from section 1 with a new branch,
and wipe every node first so no data of the first run is left.
