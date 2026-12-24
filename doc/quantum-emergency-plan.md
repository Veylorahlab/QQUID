# What to do if a signature scheme is weakened

This page is a plan, written before it is needed. It says what Quidpay users
and node operators should do if research weakens one of the signature schemes
Quidpay uses. Nothing here promises that funds cannot be lost. It is the
fastest sensible path we know of.

## When this plan applies

It applies when a credible, public result shows a practical weakness in one of
these, on classical or quantum computers:

- **The lattice scheme:** ML-DSA (the default).
- **The hash-based scheme:** SLH-DSA, which depends only on the SHAKE256 hash
  function.

A paper that lowers a security estimate by a small margin is not an emergency.

## How an emergency is declared

**The trigger.** The project declares an emergency when one of these is true:

- A standards body (NIST, or a national security agency such as the NCSC, BSI
  or ANSSI) withdraws or warns against a scheme Quidpay accepts.
- A peer-reviewed or independently reproduced result breaks a scheme, or
  brings the cost of breaking it within reach of a well-funded attacker.
- A signature is shown on any network that could only have been made by
  breaking a scheme Quidpay accepts.

**One official announcement.** There is one announcement. It is published at
the same time in three places and nowhere else first:

- the website, https://quidpay.org
- the project's Telegram channel linked from the website
- the release page of the source repository,
  https://github.com/Veylorahlab/QQUID/releases

The announcement names the weakened scheme, the release to install, the block
height at which each step below takes effect, and the steps for users. Treat
any message that appears in only one of these places, or anywhere else, as
false.

**The team never asks for coins, seed words, private keys or wallet files,
and never asks anyone to install a wallet from a link in a message.** Moving
coins in an emergency always means sending them to an address of your own
wallet, made with the official release. Anyone who says otherwise is trying to
steal.

## The three steps for the network

Each step is a tightening of the rules (a soft fork) in an emergency release,
taking effect at a block height named in the announcement.

1. **No new coins to the weak type.** From the first height, a transaction
   that pays to a new output of the weakened type is not accepted. Coins
   already there can still be moved out. This stops the problem growing.
2. **A fixed move window.** Between the first height and the cut-off height,
   owners move their coins to an address of a scheme that is still sound, with
   the steps below. The window is fixed in the announcement and is not
   shortened afterwards. It is long enough for every coin to move even if
   blocks are full; the announcement shows the calculation.
3. **The cut-off.** From the cut-off height, a signature of the weakened scheme
   is no longer enough: a spend also needs a valid hash-based signature. Coins
   still in the weakened type can then be moved only through the hash-based
   recovery key of their address, if the address was made with one. Vault
   addresses keep working, because every spend from one has a hash-based
   signature too. The rule must not simply refuse signatures of the weakened
   scheme, because a vault spend needs both kinds and would be blocked.

Every ML-DSA address the wallet makes on mainnet has such a recovery key, and a
vault address (`getnewvaultaddress`) already needs an SLH-DSA signature for every
spend. Coins at an ML-DSA address without a recovery key (made by other software,
or by a wallet from before version 1.1.0) that have not moved by the cut-off
would be frozen, which is why step 3 needs wide agreement among node operators
and miners before it is adopted.

The wallet can sign with the recovery keys already: start it with
`-spendwithrecoverykeys`, or tick "Emergency: spend with the recovery keys" in the
options of the desktop wallet and restart. New addresses and change are then
SLH-DSA addresses.

## If lattice schemes are weakened

Most coins sit in ML-DSA addresses, so this is the case that matters most.

### What is at risk first

A default Quidpay address shows only a SHA-512 hash of the spending script.
The public key appears on the chain the first time coins are spent from that
address. An attacker needs the public key to attack a signature scheme.

- Coins in an address that has **never been spent from** are behind the hash.
  They are at risk only during the minutes between sending a transaction and
  its confirmation.
- Coins in an address that **has been spent from before** have a public key on
  the chain already. Move these first.

### Steps for users

Run one command at a time. The same steps work in the desktop wallet: on the
Receive tab choose "Long-term savings (SLH-DSA)".

1. Update to the newest release before anything else.

2. Make the hash-based scheme the wallet's default for new addresses and for
   change:

       quidpay-cli setpqhdpolicy "slh-dsa-128s" "slh-dsa-128s"

3. Create a new address. It is an SLH-DSA address:

       quidpay-cli getnewaddress

4. Send all coins to that address. Replace `ADDRESS` with the address from
   step 3:

       quidpay-cli sendall '["ADDRESS"]'

5. Check that the transaction has confirmed and that the balance is at the new
   address:

       quidpay-cli getbalances

6. Stop giving out old addresses. Payments sent to them later would again sit
   behind a lattice key. Move such payments as in step 4.

7. Back up the wallet again.

### What to expect

- SLH-DSA signatures are large (7,856 bytes) and slow to make (about a second
  per input). A wallet with many small coins needs several transactions, more
  fees and more time. Start early.
- If many people move at once, blocks fill up. The block size limit grows with
  demand, but fees will rise while the rush lasts.
- SLH-DSA-SHAKE-128s is NIST category 1. It is the lowest of the standard
  levels, chosen for its smaller signatures. For category 3 or 5 use
  `"slh-dsa-192s"` or `"slh-dsa-256s"` in step 2. Their signatures are about two
  and four times as large, and so are the fees.

### Node connections

- Connections between nodes are encrypted with ML-KEM-1024, which is also a
  lattice scheme, and X25519 together. If lattices are weakened, X25519 still
  protects recorded traffic against anyone without a large quantum computer.
  Traffic that is read affects the privacy of node traffic, not the ownership of coins,
  because every block and transaction is public anyway.

## If the hash-based scheme is weakened

A weakness in SHAKE256 strong enough to break SLH-DSA would be a much wider
problem than Quidpay. If it happens:

1. Do not move coins into SLH-DSA addresses.
2. Move coins that are in SLH-DSA addresses to a new ML-DSA-87 address, with
   the steps above and `"ml-dsa-87"` in step 2.

## For node operators and miners

- Keep nodes on the newest release. An emergency release may contain new
  relay or consensus rules.
- Do not ban or filter peers by address during an emergency. It splits the
  network and slows everyone's migration.
- Follow the one official announcement (see "How an emergency is declared").
- Report problems at https://github.com/Veylorahlab/QQUID/issues. Report a
  suspected vulnerability privately first, as described in `SECURITY.md`.

## Limits of this plan

- Nobody can promise warning time. A weakness could be used before it is
  published.
- Lost or abandoned coins cannot be moved by anyone. If a scheme is broken and
  no freeze is adopted, such coins can be taken.
- This plan covers the signature schemes. It does not cover theft of wallet
  files, weak wallet passwords or software faults.
