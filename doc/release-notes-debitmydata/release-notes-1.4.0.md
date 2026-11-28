# DebitMyData Core v1.4.0

DebitMyData Core v1.4.0 is a major release. It moves DebitMyData Core to Bitcoin Core v32.1 (previously v31.1), with Bitcoin's improvements and fixes since then; it fixes a difficulty adjustment bug, which needs a coordinated upgrade; and it brings several DebitMyData fixes and a defense against 51% attacks.

**Mandatory upgrade:** every node, mining pool, explorer and wallet server must run v1.4.0 before block **165,000**, when the difficulty fix below takes effect.

### Highlights

* **Bitcoin Core v32.1 inside:** faster block validation, a transaction index half the size, a new RPC and REST server, lower memory and CPU use under heavy transaction load, more room for peers, a new fee estimator, new wallet tools and security fixes. See "From Bitcoin Core v31.1 to v32.1" below.
* **Difficulty adjustment fix** (consensus, from block 165,000): the difficulty can no longer jump far too high when it is near its minimum and blocks are slow.
* **51% attack defense:** a synced node refuses to replace more than 10 blocks of its chain (`-maxreorgdepth`).
* **DebitMyData fixes:** some valid addresses were refused, `debitmydata-cli -netinfo`, `getdifficultyalgorithm` on the test networks, startup, the default config file, translations.
* **For pools, explorers and ElectrumX servers:** set `rpcmaxconnections` (see "RPC server" below).

### Difficulty adjustment fix (consensus, from block 165,000)

LWMA, the difficulty algorithm, multiplies the average target of the last 60 blocks by their weighted solve times before dividing. With 256-bit numbers, that product can overflow when the difficulty is close to its minimum and blocks are slow: the result wraps around and the node demands a far higher difficulty instead of the minimum, at the very moment miners have left. In the worst cases one block could need thousands of times the minimum difficulty.

* From block 165,000, a product that would overflow gives the minimum difficulty, its true result. Every other case is unchanged, to the bit.
* Before block 165,000, the calculation is exactly the one of earlier versions, so every block already in the chain stays valid.
* It never happened on mainnet: a check of every block up to 154,358 found no overflow (`contrib/devtools/lwma-audit.py` repeats that check on any node). Today's mainnet difficulty is billions of times above the level where it can happen: the fix makes sure a large drop in hashrate can never stall the chain.
* The test networks (testnet, testnet4, signet) apply the fix from their first block.
* To check that a node has the fix: `getdifficultyalgorithm` shows `lwma_overflow_fix_height` and `lwma_overflow_fix_active`, and `getdeploymentinfo` lists `lwma_overflow_fix` with its height.

Nothing changes at block 165,000 itself while the difficulty stays far above its minimum: nodes that have not upgraded keep following the same chain. If the overflow case ever occurs after that block, nodes that have not upgraded will reject the chain from that point: please upgrade before.

### From Bitcoin Core v31.1 to v32.1

DebitMyData Core v1.4.0 includes Bitcoin Core 32.1 (32.0 was tagged but never released), with its bug and security fixes. The most relevant changes for DebitMyData:

**Performance and resources**
* Block validation reads spent outputs from disk in parallel (`-prevoutfetchthreads`, default 8, up to 16; 0 turns it off): faster syncing.
* The transaction index (`-txindex`) takes less than half the space once rebuilt: stop the node, delete `indexes/txindex` and restart to rebuild it (older versions can't read the new format). The spender index (`-txospenderindex`) uses less space too.
* Transaction relay uses less memory and CPU under heavy load: one global rate limit instead of one per peer (14 transactions per second by default, `-txsendrate`), plus a bandwidth limit of 12 MB of transactions per 10 minutes. `getnetworkinfo` shows both.

**Network and privacy**
* `-maxconnections` now defaults to 200 (was 125); transaction-relaying peers use at most half of the inbound slots (`-inboundrelaypercent`). Use `-maxconnections=125 -inboundrelaypercent=100` for the previous limits. Values above 2,000 are capped.
* Automatic Tor hidden services enable Tor's proof-of-work defense against denial of service.
* Private broadcast (`-privatebroadcast`): an IP address leak is fixed, the queue is capped at 10,000 transactions and each transaction at 1,000 send attempts (`getprivatebroadcastinfo` shows the attempts left).
* Coming changes: I2P's old ElGamal sessions are being retired by the I2P network (support ends in a later version), and support for CJDNS may be dropped.

**RPC server (important for pools, explorers and wallet servers)**
* The RPC/REST server is new (libevent is no longer used). A new option `-rpcmaxconnections` (default 16) limits simultaneous RPC clients: **pools, explorers and ElectrumX servers that open many connections should set a higher value**, for example `rpcmaxconnections=64`.
* Clients not allowed by `-rpcallowip` are now disconnected at once instead of receiving "403 Forbidden".
* HTTP is stricter: headers up to 8 KB, no folded header lines, conflicting `Content-Length` headers rejected.
* REST answers carry `Cache-Control` headers: data that never changes (blocks, block filters...) may be cached for a day, the rest not at all.

**RPC changes**
* `estimatesmartfee` combines the existing fee estimator with a new one based on the mempool, and returns the lower of the two (choose one with the new `options` argument). Fee estimates are now stored in `fees/`.
* `sendrawtransaction`, `testmempoolaccept` and `submitpackage` explain why a transaction's inputs are non-standard.
* Mempool RPCs add `vsize_adjusted` and `vsize_bip141`; `vsize` is deprecated. `bip125-replaceable` is removed from mempool RPCs (unless `-deprecatedrpc=bip125`), and `getmempoolinfo` no longer returns `fullrbf` (unless `-deprecatedrpc=fullrbf`).
* `getpeerinfo` no longer returns `startingheight`.
* `taproot` is no longer listed by `getdeploymentinfo`: it is always active (it was active from the first block on DebitMyData). Its `script_flags` show `TAPROOT`.
* `getblockchaininfo` shows the progress of background validation after a UTXO snapshot load.
* New RPCs: `getopenrpcinfo` (a machine-readable description of all RPCs), `exportasmap`; new `debitmydata-util getchainparams` command. `getnetworkinfo` shows the `asmap_version` when `-asmap` is used.
* `dumptxoutset` can write to a named pipe.
* PSBT RPCs create version 2 PSBTs by default (`psbt_version` to choose).

**Mining**
* `-blockmaxweight` lower than `-blockreservedweight` is now refused at startup instead of being silently adjusted.
* A new `mining` log category (`-debug=mining`): the block weight line that every block template used to write to the log now appears only with it.

**Wallet**
* New RPCs: `addhdkey`, `derivehdkey`, `exportwatchonlywallet` (a watch-only copy of a wallet, also in the GUI menu).
* `getbalances` reports a `nonmempool` balance; `gettransaction`, `listtransactions` and `listsinceblock` report `alternate_wtxids`; the `fee_reason` of new transactions says which fee rate was used.
* `send` and `sendall` are no longer experimental. `fundrawtransaction` refuses a boolean as its second argument.
* Security: a wallet name can no longer run commands through `-walletnotify`; wallet names with `..` or `.` are refused.
* `removeprunedfunds` and `-walletrbf` are deprecated. In the GUI, the "Enable Replace-By-Fee" box is removed.

**Other**
* The GUI uses Qt 6.8.4. Release builds (Guix) have new build scripts.
* `debitmydata-cli -addrinfo` counts every known address, as the node does when choosing peers.
* The `libevent` log category is removed.
* BIP 9 bits 5 to 28 no longer trigger "unknown deployment" warnings.

The full Bitcoin Core notes are in `doc/release-notes.md` and `doc/release-notes-bitcoin/`.

### DebitMyData changes

* **51% attack defense:** once synced, the node no longer switches to a chain that would replace more than 10 blocks of its active chain, however much work that chain has. Set with `-maxreorgdepth=<n>` (0: no limit; regtest: 0). To follow such a chain anyway, use `invalidateblock` on the first block after the fork, or restart with `-maxreorgdepth=0`.
* **Addresses starting "DM", "Dm", "TD" or "Td":** some valid Base58 addresses (about 1 in 24 legacy and P2SH addresses) were refused as invalid Bech32, in `validateaddress`, `sendtoaddress`, the send screen and descriptors. They are now accepted. No coins were ever at risk.
* **`debitmydata-cli -netinfo`** works again: it refused every DebitMyData node as "older than v0.21".
* **`getdifficultyalgorithm`** no longer crashes nodes on the test networks, and reports "None (fixed difficulty)" on regtest. It also shows the height from which the difficulty fix applies (`lwma_overflow_fix_height`) and whether it applies to the next block (`lwma_overflow_fix_active`): a node that shows them has the fix. `getdeploymentinfo` lists the fix too, as `lwma_overflow_fix`.
* **Startup:** the node no longer writes its whole chain state to disk at the first new block after every start (the mandatory block watcher now only runs when the mandatory block correction actually rewound the chain).
* **Default `debitmydata.conf`:** the config file created at the first start puts the seed and addnode lines in a `[main]` section, so regtest and the test networks start again with the same data folder. Existing files are not changed: if a test network refuses to start because of `-addnode`, add a line `[main]` above those lines.
* **Translations:** the smallest unit is called "data" in every language (some translations said "debits", which is 100 data).
* Documentation: the RPC ports (18557, 28557, ...) were described as Tor ports; Tor uses the P2P port + 2. Links to Bitcoin Core pull requests and issues point to Bitcoin's repository again (they pointed to DebitMyData's, where those numbers don't exist).
* Tests: Bitcoin's functional, unit and GUI tests are adapted to DebitMyData's values (35 DMD rewards, 250-block maturity, 2.5-minute blocks, addresses, keys, signatures, ports, network magic), with new tests for the difficulty adjustment (`mining_mainnet.py`, `lwma_tests`) and the reorganization limit. Regtest gets a second snapshot height (260) for the unit tests.

### Compatibility

* Consensus: identical to v1.3.x until block 165,000; the difficulty fix applies from that block.
* No reindex is needed to upgrade. Existing wallets remain compatible.
* Downgrading after the txindex is rebuilt in the new format makes the old version rebuild it.
* Software that reads the RPCs: see "RPC server" and "RPC changes" above (removed fields, stricter HTTP, the connection limit).

### Upgrade

Mandatory before block 165,000 for everyone running a node: mining pools, explorers, ElectrumX servers, exchanges and wallet servers first.
