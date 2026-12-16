# Libraries

| Name                     | Description |
|--------------------------|-------------|
| *libquidpay_cli*         | RPC client functionality used by *quidpay-cli* executable |
| *libquidpay_common*      | Home for common functionality shared by different executables and libraries. Similar to *libquidpay_util*, but higher-level (see [Dependencies](#dependencies)). |
| *libquidpay_consensus*   | Consensus functionality used by *libquidpay_node* and *libquidpay_wallet*. |
| *libquidpay_crypto*      | Hardware-optimized functions for data encryption, hashing, message authentication, and key derivation. |
| *libquidpay_kernel*      | Consensus engine and support library used for validation by *libquidpay_node*. |
| *libquidpayqt*           | GUI functionality used by *quidpay-qt* and *quidpay-gui* executables. |
| *libquidpay_ipc*         | IPC functionality used by *quidpay-node* and *quidpay-gui* executables to communicate when [`-DENABLE_IPC=ON`](multiprocess.md) is used. |
| *libquidpay_node*        | P2P and RPC server functionality used by *quidpayd* and *quidpay-qt* executables. |
| *libquidpay_util*        | Home for common functionality shared by different executables and libraries. Similar to *libquidpay_common*, but lower-level (see [Dependencies](#dependencies)). |
| *libquidpay_wallet*      | Wallet functionality used by *quidpayd* and *quidpay-wallet* executables. |
| *libquidpay_wallet_tool* | Lower-level wallet functionality used by *quidpay-wallet* executable. |
| *libquidpay_zmq*         | [ZeroMQ](../zmq.md) functionality used by *quidpayd* and *quidpay-qt* executables. |

## Conventions

- Most libraries are internal libraries and have APIs which are completely unstable! There are few or no restrictions on backwards compatibility or rules about external dependencies. An exception is *libquidpay_kernel*, which, at some future point, will have a documented external interface.

- Generally each library should have a corresponding source directory and namespace. Source code organization is a work in progress, so it is true that some namespaces are applied inconsistently, and if you look at [`add_library(quidpay_* ...)`](../../src/CMakeLists.txt) lists you can see that many libraries pull in files from outside their source directory. But when working with libraries, it is good to follow a consistent pattern like:

  - *libquidpay_node* code lives in `src/node/` in the `node::` namespace
  - *libquidpay_wallet* code lives in `src/wallet/` in the `wallet::` namespace
  - *libquidpay_ipc* code lives in `src/ipc/` in the `ipc::` namespace
  - *libquidpay_util* code lives in `src/util/` in the `util::` namespace
  - *libquidpay_consensus* code lives in `src/consensus/` in the `Consensus::` namespace

## Dependencies

- Libraries should minimize what other libraries they depend on, and only reference symbols following the arrows shown in the dependency graph below:

<table><tr><td>

```mermaid

%%{ init : { "flowchart" : { "curve" : "basis" }}}%%

graph TD;

quidpay-cli[quidpay-cli]-->libquidpay_cli;

quidpayd[quidpayd]-->libquidpay_node;
quidpayd[quidpayd]-->libquidpay_wallet;

quidpay-qt[quidpay-qt]-->libquidpay_node;
quidpay-qt[quidpay-qt]-->libquidpayqt;
quidpay-qt[quidpay-qt]-->libquidpay_wallet;

quidpay-wallet[quidpay-wallet]-->libquidpay_wallet;
quidpay-wallet[quidpay-wallet]-->libquidpay_wallet_tool;

libquidpay_cli-->libquidpay_util;
libquidpay_cli-->libquidpay_common;

libquidpay_consensus-->libquidpay_crypto;

libquidpay_common-->libquidpay_consensus;
libquidpay_common-->libquidpay_crypto;
libquidpay_common-->libquidpay_util;

libquidpay_kernel-->libquidpay_consensus;
libquidpay_kernel-->libquidpay_crypto;
libquidpay_kernel-->libquidpay_util;

libquidpay_node-->libquidpay_consensus;
libquidpay_node-->libquidpay_crypto;
libquidpay_node-->libquidpay_kernel;
libquidpay_node-->libquidpay_common;
libquidpay_node-->libquidpay_util;

libquidpayqt-->libquidpay_common;
libquidpayqt-->libquidpay_util;

libquidpay_util-->libquidpay_crypto;

libquidpay_wallet-->libquidpay_common;
libquidpay_wallet-->libquidpay_crypto;
libquidpay_wallet-->libquidpay_util;

libquidpay_wallet_tool-->libquidpay_wallet;
libquidpay_wallet_tool-->libquidpay_util;

classDef bold stroke-width:2px, font-weight:bold, font-size: smaller;
class quidpay-qt,quidpayd,quidpay-cli,quidpay-wallet bold
```
</td></tr><tr><td>

**Dependency graph**. Arrows show linker symbol dependencies. *Crypto* lib depends on nothing. *Util* lib is depended on by everything. *Kernel* lib depends only on consensus, crypto, and util.

</td></tr></table>

- The graph shows what _linker symbols_ (functions and variables) from each library other libraries can call and reference directly, but it is not a call graph. For example, there is no arrow connecting *libquidpay_wallet* and *libquidpay_node* libraries, because these libraries are intended to be modular and not depend on each other's internal implementation details. But wallet code is still able to call node code indirectly through the `interfaces::Chain` abstract class in [`interfaces/chain.h`](../../src/interfaces/chain.h) and node code calls wallet code through the `interfaces::ChainClient` and `interfaces::Chain::Notifications` abstract classes in the same file. In general, defining abstract classes in [`src/interfaces/`](../../src/interfaces/) can be a convenient way of avoiding unwanted direct dependencies or circular dependencies between libraries.

- *libquidpay_crypto* should be a standalone dependency that any library can depend on, and it should not depend on any other libraries itself.

- *libquidpay_consensus* should only depend on *libquidpay_crypto*, and all other libraries besides *libquidpay_crypto* should be allowed to depend on it.

- *libquidpay_util* should be a standalone dependency that any library can depend on, and it should not depend on other libraries except *libquidpay_crypto*. It provides basic utilities that fill in gaps in the C++ standard library and provide lightweight abstractions over platform-specific features. Since the util library is distributed with the kernel and is usable by kernel applications, it shouldn't contain functions that external code shouldn't call, like higher level code targeted at the node or wallet. (*libquidpay_common* is a better place for higher level code, or code that is meant to be used by internal applications only.)

- *libquidpay_common* is a home for miscellaneous shared code used by different Quidpay Core applications. It should not depend on anything other than *libquidpay_util*, *libquidpay_consensus*, and *libquidpay_crypto*.

- *libquidpay_kernel* should only depend on *libquidpay_util*, *libquidpay_consensus*, and *libquidpay_crypto*.

- The only thing that should depend on *libquidpay_kernel* internally should be *libquidpay_node*. GUI and wallet libraries *libquidpayqt* and *libquidpay_wallet* in particular should not depend on *libquidpay_kernel* and the unneeded functionality it would pull in, like block validation. To the extent that GUI and wallet code need scripting and signing functionality, they should be able to get it from *libquidpay_consensus*, *libquidpay_common*, *libquidpay_crypto*, and *libquidpay_util*, instead of *libquidpay_kernel*.

- GUI, node, and wallet code internal implementations should all be independent of each other, and the *libquidpayqt*, *libquidpay_node*, *libquidpay_wallet* libraries should never reference each other's symbols. They should only call each other through [`src/interfaces/`](../../src/interfaces/) abstract interfaces.

## Work in progress

- Validation code is moving from *libquidpay_node* to *libquidpay_kernel*
