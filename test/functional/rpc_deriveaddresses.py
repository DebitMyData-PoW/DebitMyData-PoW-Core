#!/usr/bin/env python3
# Copyright (c) 2018-present The Bitcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test the deriveaddresses rpc call."""
from test_framework.test_framework import DebitMyDataTestFramework
from test_framework.descriptors import descsum_create
from test_framework.util import assert_equal, assert_raises_rpc_error

class DeriveaddressesTest(DebitMyDataTestFramework):
    def set_test_params(self):
        self.num_nodes = 1

    def run_test(self):
        assert_raises_rpc_error(-5, "Missing checksum", self.nodes[0].deriveaddresses, "a")

        descriptor = "wpkh(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/1/0)#a6dqzgls"
        address = "dmrt1qjqmxmkpmxt80xz4y3746zgt0q3u3ferrh7nd86"
        assert_equal(self.nodes[0].deriveaddresses(descriptor), [address])

        descriptor = descriptor[:-9]
        assert_raises_rpc_error(-5, "Missing checksum", self.nodes[0].deriveaddresses, descriptor)

        descriptor_pubkey = "wpkh(tdmpVzXAgfxGVDu8AFNuk9UMH3fjmNRvkd6ZrLQczEryrez47sGXGcgJHGX47N8ojYH8jcKXv4sPvsSsZxKLMcy8fMXAJ6NmTs61yAGa4EyJM3se/1/1/0)#zgkkm9z9"
        address = "dmrt1qjqmxmkpmxt80xz4y3746zgt0q3u3ferrh7nd86"
        assert_equal(self.nodes[0].deriveaddresses(descriptor_pubkey), [address])

        ranged_descriptor = "wpkh(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/1/*)#etplvjln"
        assert_equal(self.nodes[0].deriveaddresses(ranged_descriptor, [1, 2]), ["dmrt1qhku5rq7jz8ulufe2y6fkcpnlvpsta7rqn7ml82", "dmrt1qpgptk2gvshyl0s9lqshsmx932l9ccsv2ul9ehw"])
        assert_equal(self.nodes[0].deriveaddresses(ranged_descriptor, 2), [address, "dmrt1qhku5rq7jz8ulufe2y6fkcpnlvpsta7rqn7ml82", "dmrt1qpgptk2gvshyl0s9lqshsmx932l9ccsv2ul9ehw"])

        ranged_descriptor = descsum_create("wpkh(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/<0;1>/*)")
        assert_equal(self.nodes[0].deriveaddresses(ranged_descriptor, [1, 2]), [["dmrt1q7c8mdmdktrzs8xgpjmqw90tjn65j5a3y5ymwma", "dmrt1qs6n37uzu0v0qfzf0r0csm0dwa7prc0v56kzawp"], ["dmrt1qhku5rq7jz8ulufe2y6fkcpnlvpsta7rqn7ml82", "dmrt1qpgptk2gvshyl0s9lqshsmx932l9ccsv2ul9ehw"]])

        assert_raises_rpc_error(-8, "Range should not be specified for an un-ranged descriptor", self.nodes[0].deriveaddresses, descsum_create("wpkh(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/1/0)"), [0, 2])

        assert_raises_rpc_error(-8, "Range must be specified for a ranged descriptor", self.nodes[0].deriveaddresses, descsum_create("wpkh(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/1/*)"))
        assert_raises_rpc_error(-8, "Range must be specified for a ranged descriptor", self.nodes[0].deriveaddresses, descsum_create("wpkh(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/1/*)"), None)

        assert_raises_rpc_error(-8, "End of range is too high", self.nodes[0].deriveaddresses, descsum_create("wpkh(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/1/*)"), 10000000000)

        assert_raises_rpc_error(-8, "Range is too large", self.nodes[0].deriveaddresses, descsum_create("wpkh(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/1/*)"), [1000000000, 2000000000])

        assert_raises_rpc_error(-8, "Range specified as [begin,end] must not have begin after end", self.nodes[0].deriveaddresses, descsum_create("wpkh(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/1/*)"), [2, 0])

        assert_raises_rpc_error(-8, "Range should be greater or equal than 0", self.nodes[0].deriveaddresses, descsum_create("wpkh(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/1/*)"), [-1, 0])

        combo_descriptor = descsum_create("combo(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/1/0)")
        assert_equal(self.nodes[0].deriveaddresses(combo_descriptor), ["TP7jWUshV2kbNakShdh99WSL2bxJ9NTfRB", address, "Tuypw9vMwP4cMdUjdn5rCj91EATAzZBgj8"])

        # P2PK does not have a valid address
        assert_raises_rpc_error(-5, "Descriptor does not have a corresponding address", self.nodes[0].deriveaddresses, descsum_create("pk(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj)"))

        # Before #26275, debitmydatad would crash when deriveaddresses was
        # called with derivation index 2147483647, which is the maximum
        # positive value of a signed int32, and - currently - the
        # maximum value that the deriveaddresses debitmydata RPC call
        # accepts as derivation index.
        assert_equal(self.nodes[0].deriveaddresses(descsum_create("wpkh(tdmvVx9jeFmwRTE49TYnqbEDQC1QD32VrdU6GUJAGre3tnXoy1y73xoUpewRTZP6SEs14enL3fCY66z9tcaeix8potXkS82U9byRkk9JDuMPvJyj/1/1/*)"), [2147483647, 2147483647]), ["dmrt1qtzs23vgzpreks5gtygwxf8tv5rldxvvszz0cux"])

        hardened_without_privkey_descriptor = descsum_create("wpkh(tdmpVzXAgfxGVDu8AFNuk9UMH3fjmNRvkd6ZrLQczEryrez47sGXGcgJHGX47N8ojYH8jcKXv4sPvsSsZxKLMcy8fMXAJ6NmTs61yAGa4EyJM3se/1'/1/0)")
        assert_raises_rpc_error(-5, "Cannot derive script without private keys", self.nodes[0].deriveaddresses, hardened_without_privkey_descriptor)

        bare_multisig_descriptor = descsum_create("multi(1,tdmpVzXAgfxGVDu8AFNuk9UMH3fjmNRvkd6ZrLQczEryrez47sGXGcgJHGX47N8ojYH8jcKXv4sPvsSsZxKLMcy8fMXAJ6NmTs61yAGa4EyJM3se/1/1/0,tdmpVzXAgfxGVDu8AFNuk9UMH3fjmNRvkd6ZrLQczEryrez47sGXGcgJHGX47N8ojYH8jcKXv4sPvsSsZxKLMcy8fMXAJ6NmTs61yAGa4EyJM3se/1/1/1)")
        assert_raises_rpc_error(-5, "Descriptor does not have a corresponding address", self.nodes[0].deriveaddresses, bare_multisig_descriptor)

if __name__ == '__main__':
    DeriveaddressesTest(__file__).main()
