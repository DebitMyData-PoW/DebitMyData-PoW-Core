# Various test vectors

## mainnet_alt.json

An alternate mainnet chain of 259 blocks for `mining_mainnet.py`, which tests the
difficulty adjustment: the legacy retarget every 8 blocks until `LWMAHeight`
(120), then LWMA at every block. The blocks' timestamps follow a plan (see the
test's description) that takes the difficulty up and back down to its minimum.

Each block is deterministic except for its timestamp and nonce: its coinbase
pays to `OP_TRUE`, and its nBits is the one the test computes. Only the
timestamps and nonces are stored, and the test rebuilds the chain from them
without redoing the proof-of-work.

To generate it again (after a change to the plan or to the consensus rules),
mine it with the CPU, in Python (about 300 million hashes: a few minutes):

```sh
build/test/functional/mining_mainnet.py --gen-test-data
```
