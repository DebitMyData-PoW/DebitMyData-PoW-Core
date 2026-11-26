#!/usr/bin/env python3
# Copyright (c) 2025-present The Bitcoin Core developers
# Copyright (c) 2026 The DebitMyData developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test mining on an alternate mainnet: the difficulty adjustment

Test the difficulty adjustment, and the mining RPCs that show it, which regtest doesn't have
(its difficulty never changes).

DebitMyData's mainnet adjusts the difficulty every 8 blocks (20 minutes of 2.5-minute blocks)
until LWMAHeight (120), then at every block with LWMA, a weighted average of the last 60 blocks.
This test computes each block's nBits itself, as src/pow.cpp does, and builds an alternate
mainnet chain of 259 blocks with them: every block being accepted shows the node requires the
same. The blocks' timestamps follow a plan:

- blocks 1-119, 3 minutes apart: the legacy adjustment raises the genesis block's nBits to the
  minimum difficulty (powLimit) at block 8, and keeps it there.
- blocks 120-179, 2.5 minutes apart: LWMA keeps the minimum difficulty.
- blocks 180-219, 1 minute apart: LWMA raises the difficulty at every block. Block 200 has a
  timestamp before its parent's, which counts as 1 second.
- blocks 220-259, 5 minutes apart: the difficulty goes back down to its minimum. Block 225 comes
  50 minutes after its parent, which counts as 6 x 2.5 minutes only.

The chain's timestamps and nonces are in data/mainnet_alt.json. --gen-test-data mines it again
with the CPU (about 300 million hashes: a few minutes).
"""

import hashlib
import json
import os
import struct

from test_framework.blocktools import (
    create_coinbase,
    nbits_str,
    target_str,
)
from test_framework.messages import (
    CBlock,
    uint256_from_compact,
)
from test_framework.test_framework import DebitMyDataTestFramework
from test_framework.util import (
    assert_equal,
    assert_greater_than,
    assert_not_equal,
)

# Mainnet's consensus parameters (src/kernel/chainparams.cpp)
POW_LIMIT = int("00000fff" + "f" * 56, 16)
POW_TARGET_SPACING = 150
POW_TARGET_TIMESPAN = 20 * 60
DIFFICULTY_ADJUSTMENT_INTERVAL = POW_TARGET_TIMESPAN // POW_TARGET_SPACING
LWMA_HEIGHT = 120
LWMA_WINDOW = 60
HALVING_INTERVAL = 300000

COINBASE_SCRIPT_PUBKEY = "51"  # OP_TRUE
CHAIN_LENGTH = 259
OUT_OF_ORDER_HEIGHT = 200
LONG_GAP_HEIGHT = 225


def compact_from_target(target):
    """arith_uint256::GetCompact"""
    size = (target.bit_length() + 7) // 8
    compact = target << (8 * (3 - size)) if size <= 3 else target >> (8 * (size - 3))
    if compact & 0x00800000:
        compact >>= 8
        size += 1
    return compact | (size << 24)


POW_LIMIT_BITS = compact_from_target(POW_LIMIT)


def lwma_next_bits(times, bits, height, *, cap_solvetime=True, keep_order=True):
    """LwmaCalculateNextWorkRequired: the nBits of the block after `height`."""
    n = min(LWMA_WINDOW, height)
    k = n * (n + 1) * POW_TARGET_SPACING // 2
    previous = times[height - n]
    # The blocks before LWMAHeight count with the target of the last one of them.
    transition = uint256_from_compact(bits[LWMA_HEIGHT - 1]) if height >= LWMA_HEIGHT - 1 else None
    sum_target = weighted_solvetimes = 0
    for weight, i in enumerate(range(height - n + 1, height + 1), start=1):
        this = max(times[i], previous + 1) if keep_order else times[i]
        solvetime = this - previous
        if cap_solvetime:
            solvetime = min(6 * POW_TARGET_SPACING, solvetime)
        previous = this
        weighted_solvetimes += solvetime * weight
        sum_target += transition if i < LWMA_HEIGHT and transition is not None else uint256_from_compact(bits[i])
    next_target = sum_target // n * weighted_solvetimes // k
    return compact_from_target(min(next_target, POW_LIMIT))


def next_bits(times, bits, height, **kwargs):
    """GetNextWorkRequired: the nBits of the block after `height`."""
    if height + 1 >= LWMA_HEIGHT:
        return lwma_next_bits(times, bits, height, **kwargs)
    if (height + 1) % DIFFICULTY_ADJUSTMENT_INTERVAL != 0:
        return bits[height]
    timespan = times[height] - times[height - (DIFFICULTY_ADJUSTMENT_INTERVAL - 1)]
    timespan = min(max(timespan, POW_TARGET_TIMESPAN // 4), POW_TARGET_TIMESPAN * 4)
    return compact_from_target(min(uint256_from_compact(bits[height]) * timespan // POW_TARGET_TIMESPAN, POW_LIMIT))


def planned_times(genesis_time):
    times = [genesis_time]
    for height in range(1, CHAIN_LENGTH + 1):
        if height < LWMA_HEIGHT:
            step = 180
        elif height < 180:
            step = 150
        elif height < 220:
            step = -30 if height == OUT_OF_ORDER_HEIGHT else 60
        else:
            step = 3000 if height == LONG_GAP_HEIGHT else 300
        times.append(times[-1] + step)
    return times


def grind(block):
    """The block's nonce, found with the CPU."""
    header = block.serialize()[:76]
    target = uint256_from_compact(block.nBits)
    sha256 = hashlib.sha256
    for nonce in range(2**32):
        if int.from_bytes(sha256(sha256(header + struct.pack("<I", nonce)).digest()).digest(), "little") <= target:
            return nonce
    raise AssertionError("no nonce found")


class MiningMainnetTest(DebitMyDataTestFramework):

    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.chain = "" # main

    def add_options(self, parser):
        parser.add_argument(
            '--datafile',
            default='data/mainnet_alt.json',
            help='Block data file (default: %(default)s)',
        )
        parser.add_argument(
            '--gen-test-data',
            dest='gen_test_data',
            default=False,
            action='store_true',
            help='Mine the blocks again and write the data file',
        )

    def mine(self, node, height, prev_hash, time, bits, nonce=None):
        block = CBlock()
        block.nVersion = 0x20000000
        block.hashPrevBlock = int(prev_hash, 16)
        block.nTime = time
        block.nBits = bits
        block.vtx = [create_coinbase(height, script_pubkey=bytes.fromhex(COINBASE_SCRIPT_PUBKEY), halving_period=HALVING_INTERVAL)]
        block.hashMerkleRoot = block.calc_merkle_root()
        block.nNonce = grind(block) if nonce is None else nonce
        assert_equal(node.submitblock(block.serialize(with_witness=False).hex()), None)
        assert_equal(node.getbestblockhash(), block.hash_hex)
        return block

    def run_test(self):
        node = self.nodes[0]
        # Clear disk space warning
        node.stderr.seek(0)
        node.stderr.truncate()
        path = os.path.join(os.path.dirname(os.path.realpath(__file__)), self.options.datafile)

        genesis = node.getblock(node.getbestblockhash())
        times = planned_times(genesis['time'])
        bits = [int(genesis['bits'], 16)]
        if self.options.gen_test_data:
            self.log.info("Mine the alternative mainnet blocks (a few minutes)")
            nonces = []
        else:
            self.log.info("Load the alternative mainnet blocks")
            with open(path) as f:
                data = json.load(f)
            assert_equal(data['timestamps'], times[1:])
            nonces = data['nonces']
            assert_equal(len(nonces), CHAIN_LENGTH)

        self.log.info("Every block's nBits, as computed here, is the one the node requires")
        prev_hash = genesis['hash']
        for height in range(1, CHAIN_LENGTH + 1):
            required = next_bits(times, bits, height - 1)
            info = node.getmininginfo()
            assert_equal(info['next']['height'], height)
            assert_equal(info['next']['bits'], nbits_str(required))
            bits.append(required)
            if self.options.gen_test_data:
                nonces.append(self.mine(node, height, prev_hash, times[height], required).nNonce)
            else:
                self.mine(node, height, prev_hash, times[height], required, nonces[height - 1])
            prev_hash = node.getbestblockhash()
        assert_equal(node.getblockcount(), CHAIN_LENGTH)

        if self.options.gen_test_data:
            with open(path, 'w') as f:
                json.dump({'timestamps': times[1:], 'nonces': nonces}, f, indent=0)
                f.write('\n')
            self.log.info(f"Wrote {path}")

        def target(height):
            return uint256_from_compact(bits[height])

        self.log.info("Legacy adjustment: the minimum difficulty from block 8, every 8 blocks")
        assert_equal(bits[7], int(genesis['bits'], 16))
        assert_not_equal(bits[7], POW_LIMIT_BITS)
        for height in range(8, LWMA_HEIGHT):
            assert_equal(bits[height], POW_LIMIT_BITS)

        self.log.info("LWMA: blocks 2.5 minutes apart keep the minimum difficulty")
        for height in range(LWMA_HEIGHT, 181):
            assert_equal(bits[height], POW_LIMIT_BITS)

        self.log.info("LWMA: faster blocks raise the difficulty at every block")
        for height in range(182, 221):
            assert_greater_than(target(height - 1), target(height))
        assert_greater_than(POW_LIMIT, 2 * target(220))

        self.log.info("LWMA: a timestamp before its parent's counts as a 1-second block")
        assert_not_equal(next_bits(times, bits, OUT_OF_ORDER_HEIGHT, keep_order=False), bits[OUT_OF_ORDER_HEIGHT + 1])

        self.log.info("LWMA: a block counts for 6 x 2.5 minutes at most")
        assert_not_equal(next_bits(times, bits, LONG_GAP_HEIGHT, cap_solvetime=False), bits[LONG_GAP_HEIGHT + 1])

        self.log.info("LWMA: slower blocks lower the difficulty back to its minimum")
        for height in range(222, 245):
            assert_greater_than(target(height), target(height - 1))
        assert_equal(bits[CHAIN_LENGTH], POW_LIMIT_BITS)

        self.log.info("getmininginfo shows the current and next difficulty")
        mining_info = node.getmininginfo()
        assert_equal(mining_info['blocks'], CHAIN_LENGTH)
        assert_equal(mining_info['bits'], nbits_str(POW_LIMIT_BITS))
        assert_equal(mining_info['target'], target_str(uint256_from_compact(POW_LIMIT_BITS)))
        assert_equal(mining_info['next']['height'], CHAIN_LENGTH + 1)
        assert_equal(mining_info['next']['bits'], nbits_str(POW_LIMIT_BITS))

        self.log.info("getblock RPC should show historical target")
        block_info = node.getblock(node.getblockhash(220))
        assert_equal(block_info['bits'], nbits_str(bits[220]))
        assert_equal(block_info['target'], target_str(target(220)))
        assert_greater_than(block_info['difficulty'], 2 * node.getblock(node.getblockhash(CHAIN_LENGTH))['difficulty'])


if __name__ == '__main__':
    MiningMainnetTest(__file__).main()
