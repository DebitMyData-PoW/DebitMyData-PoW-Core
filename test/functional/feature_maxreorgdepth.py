#!/usr/bin/env python3
# Copyright (c) 2026 The DebitMyData developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test -maxreorgdepth.

Once synced, a node does not switch to a chain that would replace more than -maxreorgdepth
blocks of its active chain, however much work that chain has. A shallower reorganization
happens as usual. invalidateblock, or a restart with -maxreorgdepth=0, follows the other
chain anyway.

node0 has -maxreorgdepth=3. node1 has no limit (the regtest default), and mines the competing
chains while the two are disconnected. Blocks are mined to anyone-can-spend scripts, one per
node so that their blocks differ, so the test needs no wallet and no address.
"""

from test_framework.test_framework import DebitMyDataTestFramework
from test_framework.util import assert_equal

MAX_DEPTH = 3
REFUSED = "was refused"


class MaxReorgDepthTest(DebitMyDataTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        self.extra_args = [[f"-maxreorgdepth={MAX_DEPTH}"], []]

    def mine(self, node, count, sync=True):
        """Mines count blocks on node; returns their hashes."""
        descriptor = self.descriptors[self.nodes.index(node)]
        return self.generatetodescriptor(node, count, descriptor, sync_fun=None if sync else self.no_op)

    def fork(self, ours, theirs):
        """node0 mines `ours` blocks and node1 `theirs`, disconnected. Returns both tips and
        node0's first block after the fork."""
        self.disconnect_nodes(0, 1)
        first = self.mine(self.nodes[0], 1, sync=False)[0]
        if ours > 1:
            self.mine(self.nodes[0], ours - 1, sync=False)
        self.mine(self.nodes[1], theirs, sync=False)
        return self.nodes[0].getbestblockhash(), self.nodes[1].getbestblockhash(), first

    def wait_for_block(self, node, blockhash):
        """Until node has downloaded the block (not only its header), on whatever chain."""
        def have():
            tips = {t["hash"]: t["status"] for t in node.getchaintips()}
            return tips.get(blockhash) in ("active", "valid-headers", "valid-fork")
        self.wait_until(have)

    def warnings(self, node):
        return " ".join(node.getblockchaininfo()["warnings"])

    def run_test(self):
        node0, node1 = self.nodes
        # OP_TRUE and OP_2: both spendable by anyone, and different, so the two nodes' blocks differ.
        self.descriptors = [node0.getdescriptorinfo(f"raw({script})")["descriptor"] for script in ("51", "52")]

        self.log.info("Build a common chain; both nodes leave initial block download")
        self.mine(node1, 10)
        assert_equal(node0.getblockcount(), 10)

        self.log.info(f"A reorganization of 2 blocks (not more than {MAX_DEPTH}) happens as usual")
        _, theirs, _ = self.fork(2, 3)
        self.connect_nodes(0, 1)
        self.sync_blocks()
        assert_equal(node0.getbestblockhash(), theirs)
        assert REFUSED not in self.warnings(node0)

        self.log.info(f"A reorganization of 4 blocks (more than {MAX_DEPTH}) is refused, though the chain has more work")
        ours, theirs, _ = self.fork(4, 6)
        with node0.assert_debug_log([f"Refused a reorganization of 4 blocks, deeper than -maxreorgdepth={MAX_DEPTH}"]):
            self.connect_nodes(0, 1)
            self.wait_for_block(node0, theirs)
        assert_equal(node0.getbestblockhash(), ours)
        assert_equal(node1.getbestblockhash(), theirs)
        assert REFUSED in self.warnings(node0)
        self.log.info("The peers stay connected: the other chain is refused, not treated as invalid")
        assert_equal(len(node0.getpeerinfo()), 1)

        self.log.info("Blocks arriving on the refused chain are refused too")
        theirs = self.mine(node1, 2, sync=False)[-1]
        self.wait_for_block(node0, theirs)
        assert_equal(node0.getbestblockhash(), ours)

        self.log.info("Once node0's chain has the most work again, node1 follows it and the warning ends")
        ours = self.mine(node0, 5, sync=False)[-1]
        self.sync_blocks()
        assert_equal(node1.getbestblockhash(), ours)
        assert REFUSED not in self.warnings(node0)

        self.log.info("invalidateblock on node0's first block after the fork follows the other chain")
        ours, theirs, first = self.fork(4, 6)
        self.connect_nodes(0, 1)
        self.wait_for_block(node0, theirs)
        assert_equal(node0.getbestblockhash(), ours)
        node0.invalidateblock(first)
        assert_equal(node0.getbestblockhash(), theirs)
        self.sync_blocks()

        self.log.info("A restart with -maxreorgdepth=0 follows the chain with the most work")
        ours, theirs, _ = self.fork(4, 6)
        self.connect_nodes(0, 1)
        self.wait_for_block(node0, theirs)
        assert_equal(node0.getbestblockhash(), ours)
        self.restart_node(0, extra_args=["-maxreorgdepth=0"])
        self.wait_until(lambda: node0.getbestblockhash() == theirs)
        self.connect_nodes(0, 1)
        self.sync_blocks()

        self.log.info("An invalid -maxreorgdepth stops the node at startup")
        self.stop_node(0)
        node0.assert_start_raises_init_error(
            ["-maxreorgdepth=-1"],
            "Error: Invalid -maxreorgdepth (-1): it must be from 0 (no limit) to 1000000",
        )


if __name__ == "__main__":
    MaxReorgDepthTest(__file__).main()
