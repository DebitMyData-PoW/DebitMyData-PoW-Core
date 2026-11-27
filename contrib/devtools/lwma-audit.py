#!/usr/bin/env python3
# Copyright (c) 2026 The DebitMyData developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Audit the LWMA difficulty of every block of a DebitMyData mainnet node.

For every block, this script computes the nBits the node required (the same calculation as
src/pow.cpp, with its 256-bit arithmetic) and checks it against the block's real nBits. Then
it reports every block where the LWMA multiplication went past 2^256 (the overflow), whether
that changed the required difficulty, and how close the current chain is to it.

It only reads from the node (getblockcount, getblockhash, getblockheader), with the node's
RPC cookie, or rpcuser/rpcpassword from its config file. It never prints them.

Usage, on the machine running the node (Python 3.8 or later, nothing to install):
    python3 lwma-audit.py
    python3 lwma-audit.py --datadir /path/to/datadir
    python3 lwma-audit.py --conf /path/to/debitmydata.conf --rpcport 18557
"""

import argparse
import base64
import csv
import json
import os
import sys
import urllib.error
import urllib.request

# Mainnet consensus parameters (src/kernel/chainparams.cpp)
POW_LIMIT = int("00000fff" + "f" * 56, 16)
T = 150                      # nPowTargetSpacing
TIMESPAN = 20 * 60           # nPowTargetTimespan (legacy retarget)
INTERVAL = TIMESPAN // T     # legacy retarget every 8 blocks
LWMA_HEIGHT = 120
N_FULL = 60
MOD = 2**256


def compact_from_target(target):
    size = (target.bit_length() + 7) // 8
    compact = target << (8 * (3 - size)) if size <= 3 else target >> (8 * (size - 3))
    if compact & 0x00800000:
        compact >>= 8
        size += 1
    return compact | (size << 24)


def target_from_compact(bits):
    size = bits >> 24
    word = bits & 0x007fffff
    return word >> (8 * (3 - size)) if size <= 3 else word << (8 * (size - 3))


POW_LIMIT_BITS = compact_from_target(POW_LIMIT)


def lwma(times, bits, height):
    """LwmaCalculateNextWorkRequired for the block after `height` (mainnet: no testnet rules).

    Returns (nBits with the v1.3.5 arithmetic, nBits with the fix, product / 2^256, average target)."""
    n = min(N_FULL, height)
    k = n * (n + 1) * T // 2
    previous = times[height - n]
    transition = target_from_compact(bits[LWMA_HEIGHT - 1]) if height >= LWMA_HEIGHT - 1 else None
    sum_target = t = 0
    for j, i in enumerate(range(height - n + 1, height + 1), start=1):
        this = max(times[i], previous + 1)
        t += min(6 * T, this - previous) * j
        previous = this
        sum_target += transition if (i < LWMA_HEIGHT and transition is not None) else target_from_compact(bits[i])
    sum_target %= MOD
    product = (sum_target // n) * t
    now = min((product % MOD) // k, POW_LIMIT)
    fixed = POW_LIMIT if product >= MOD else now
    return compact_from_target(now), compact_from_target(fixed), product / MOD, sum_target // n


def legacy(times, bits, height):
    """GetNextWorkRequired before LWMAHeight: retarget every 8 blocks (mainnet)."""
    if (height + 1) % INTERVAL != 0:
        return bits[height]
    span = times[height] - times[height - (INTERVAL - 1)]
    span = min(max(span, TIMESPAN // 4), TIMESPAN * 4)
    return compact_from_target(min(target_from_compact(bits[height]) * span // TIMESPAN, POW_LIMIT))


class Rpc:
    def __init__(self, url, auth):
        self.url = url
        self.auth = "Basic " + base64.b64encode(auth.encode()).decode()

    def batch(self, calls):
        body = json.dumps([{"jsonrpc": "1.0", "id": i, "method": m, "params": p} for i, (m, p) in enumerate(calls)])
        headers = {"Authorization": self.auth, "Content-Type": "application/json"}
        request = urllib.request.Request(self.url, body.encode(), headers)
        try:
            with urllib.request.urlopen(request, timeout=120) as response:
                replies = json.load(response)
        except urllib.error.HTTPError as e:
            sys.exit(f"RPC error: HTTP {e.code} (wrong credentials, or the node refuses RPC from here)")
        except urllib.error.URLError as e:
            sys.exit(f"Cannot reach the node at {self.url}: {e.reason}")
        replies.sort(key=lambda r: r["id"])
        for r in replies:
            if r.get("error"):
                sys.exit(f"RPC error: {r['error']}")
        return [r["result"] for r in replies]


def credentials(args):
    """The node's cookie, or rpcuser/rpcpassword from its config file (never printed)."""
    cookie = args.cookie or os.path.join(args.datadir, ".cookie")
    if os.path.exists(cookie):
        with open(cookie) as f:
            return f.read().strip()
    conf = args.conf or os.path.join(args.datadir, "debitmydata.conf")
    if os.path.exists(conf):
        user = password = None
        section = ""
        with open(conf) as f:
            for line in f:
                line = line.split("#", 1)[0].strip()
                if line.startswith("[") and line.endswith("]"):
                    section = line[1:-1]
                elif "=" in line and section in ("", "main"):
                    key, value = (s.strip() for s in line.split("=", 1))
                    if key == "rpcuser":
                        user = value
                    elif key == "rpcpassword":
                        password = value
        if user and password:
            return f"{user}:{password}"
    sys.exit(f"No RPC cookie ({cookie}) and no rpcuser/rpcpassword in {conf}. Use --datadir, --cookie or --conf.")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--datadir", default=os.path.expanduser("~/.debitmydata"), help="node data folder (default: %(default)s)")
    parser.add_argument("--cookie", help="RPC cookie file (default: <datadir>/.cookie)")
    parser.add_argument("--conf", help="config file with rpcuser/rpcpassword, used if there is no cookie "
                        "(default: <datadir>/debitmydata.conf)")
    parser.add_argument("--rpchost", default="127.0.0.1")
    parser.add_argument("--rpcport", type=int, default=18557)
    parser.add_argument("--csv", default="lwma-audit.csv", help="file for the list of overflow blocks (default: %(default)s)")
    args = parser.parse_args()

    rpc = Rpc(f"http://{args.rpchost}:{args.rpcport}/", credentials(args))
    tip = rpc.batch([("getblockcount", [])])[0]
    print(f"Reading {tip + 1} block headers...")
    times, bits = [], []
    step = 1000
    for start in range(0, tip + 1, step):
        heights = range(start, min(start + step, tip + 1))
        hashes = rpc.batch([("getblockhash", [h]) for h in heights])
        for header in rpc.batch([("getblockheader", [h]) for h in hashes]):
            times.append(header["time"])
            bits.append(int(header["bits"], 16))
    if tip < LWMA_HEIGHT:
        sys.exit("The chain is shorter than LWMAHeight: nothing to audit.")

    mismatches, overflows, closest = [], [], (0.0, None)
    for height in range(1, tip + 1):
        if height >= LWMA_HEIGHT:
            now, fixed, ratio, _ = lwma(times, bits, height - 1)
            if ratio >= 1:
                overflows.append((height, now, fixed, ratio))
            elif ratio > closest[0]:
                closest = (ratio, height)
        else:
            now = legacy(times, bits, height - 1)
        if now != bits[height]:
            mismatches.append((height, now, bits[height]))

    with open(args.csv, "w", newline="") as f:
        out = csv.writer(f)
        out.writerow(["height", "nBits required (v1.3.5)", "nBits with the fix", "same", "product / 2^256"])
        for height, now, fixed, ratio in overflows:
            out.writerow([height, f"{now:08x}", f"{fixed:08x}", now == fixed, f"{ratio:.4f}"])

    print(f"Blocks checked: 1 to {tip} (LWMA from {LWMA_HEIGHT})")
    if mismatches:
        print(f"WARNING: {len(mismatches)} block(s) have another nBits than this script computes, so its results")
        print("can't be trusted until that is understood. First ones (height, computed, real):")
        for height, now, real in mismatches[:10]:
            print(f"  {height}  {now:08x}  {real:08x}")
    else:
        print("Every block's nBits matches this script's calculation (the audit is reliable).")
    changed = [o for o in overflows if o[1] != o[2]]
    print(f"Blocks where the LWMA multiplication overflowed: {len(overflows)}")
    print(f"  of which the required difficulty was wrong (the fix would have given the minimum): {len(changed)}")
    for height, now, fixed, ratio in changed[:20]:
        times_harder = target_from_compact(fixed) / target_from_compact(now)
        print(f"  block {height}: required {now:08x}, about {times_harder:,.2f} x the minimum")
    if overflows:
        print(f"  (all overflow blocks are listed in {args.csv})")
    if closest[1] is not None:
        print(f"Closest without overflow: block {closest[1]}, product at {closest[0]:.2g} x 2^256 (an overflow is 1 or more)")

    now, fixed, ratio, average = lwma(times, bits, tip)
    # The weighted solve time t is at most 1830 x 900 s, so an overflow needs an average target of at
    # least 2^256 / 1,647,000: an average difficulty of at most about 1.57 x the minimum.
    t_max = N_FULL * (N_FULL + 1) // 2 * 6 * T
    danger = POW_LIMIT / -(-MOD // t_max)
    print(f"Now (next block {tip + 1}): the last 60 blocks average {POW_LIMIT / average:,.2f} x the minimum difficulty")
    if ratio >= 1:
        print("  The next block's difficulty already comes from an overflow.")
    elif POW_LIMIT / average > danger:
        print(f"  An overflow needs that average at {danger:.2f} x the minimum or less, with slow blocks: the network's")
        print(f"  hashrate would have to fall about {POW_LIMIT / average / danger:,.0f} times first.")
    else:
        print(f"  That is low enough for an overflow if blocks get slow (product now at {ratio:.1%} of 2^256).")


if __name__ == "__main__":
    main()
