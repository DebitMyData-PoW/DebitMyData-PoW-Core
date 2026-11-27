// Copyright (c) 2026 The DebitMyData developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <arith_uint256.h>
#include <chain.h>
#include <chainparams.h>
#include <consensus/params.h>
#include <pow.h>
#include <primitives/block.h>
#include <random.h>
#include <test/util/setup_common.h>
#include <util/chaintype.h>

#include <boost/test/unit_test.hpp>

#include <cstdint>
#include <limits>
#include <vector>

BOOST_FIXTURE_TEST_SUITE(lwma_tests, BasicTestingSetup)

namespace {
constexpr int64_t LWMA_WINDOW{60};
constexpr uint32_t POW_LIMIT_BITS{0x1e0fffff}; // mainnet powLimit, as nBits
constexpr int NEVER{std::numeric_limits<int>::max()};

//! Fills `blocks` with a chain: every block has nBits `bits`, and block i comes steps[(i - 1) % steps.size()]
//! seconds after block i - 1 (a negative step gives a timestamp before its parent's).
void MakeChain(std::vector<CBlockIndex>& blocks, uint32_t bits, const std::vector<int64_t>& steps)
{
    int64_t time{1771620622}; // mainnet genesis time
    for (size_t i{0}; i < blocks.size(); ++i) {
        if (i > 0) time += steps[(i - 1) % steps.size()];
        blocks[i].pprev = i > 0 ? &blocks[i - 1] : nullptr;
        blocks[i].nHeight = i;
        blocks[i].nTime = time;
        blocks[i].nBits = bits;
    }
}

//! The nBits the block after `tip` must have, on mainnet with LWMAFixHeight = fix_height.
uint32_t NextBits(const CBlockIndex& tip, int fix_height)
{
    Consensus::Params params{CChainParams::Main()->GetConsensus()};
    params.LWMAFixHeight = fix_height;
    CBlockHeader header;
    header.nTime = tip.nTime + params.nPowTargetSpacing;
    return GetNextWorkRequired(&tip, &header, params);
}

struct Case {
    uint32_t bits;
    std::vector<int64_t> steps;
    uint32_t before_fix; //!< v1.3.5 arithmetic: the product wraps around past 2^256
    uint32_t with_fix;
};

// Expected values computed with Python's unlimited integers (an independent implementation of the
// same formula), for a 300-block mainnet chain: the next block is 300, with all 60 blocks of its
// window after LWMAHeight.
const std::vector<Case> CASES{
    {0x1e0fffff, {150}, 0x1e0fffff, 0x1e0fffff},  // product 0.26 x 2^256
    {0x1e0fffff, {572}, 0x1e0fffff, 0x1e0fffff},  // 0.998: the slowest blocks without overflow
    {0x1e0fffff, {573}, 0x1c31a8c6, 0x1e0fffff},  // 1.0000: wrapped around, 21,115 x the minimum
    {0x1e0fffff, {600}, 0x1e02e179, 0x1e0fffff},  // 1.047: 5.55 x the minimum
    {0x1e0fffff, {700}, 0x1e0d8c23, 0x1e0fffff},  // 1.22
    {0x1e0fffff, {722}, 0x1e0fe4e2, 0x1e0fffff},  // 1.260
    {0x1e0fffff, {723}, 0x1e0fffff, 0x1e0fffff},  // 1.262: wrapped, but still above powLimit
    {0x1e0fffff, {900}, 0x1e0fffff, 0x1e0fffff},  // 1.57
    {0x1e0fffff, {3600}, 0x1e0fffff, 0x1e0fffff}, // a block counts for 900 s at most
    {0x1e0d5555, {150}, 0x1e0d5555, 0x1e0d5555},  // 1.2 x the minimum difficulty
    {0x1e0d5555, {700}, 0x1e011a5f, 0x1e0fffff},  // 1.018: overflow above the minimum difficulty too
    {0x1b0404cb, {150}, 0x1b0404cb, 0x1b0404cb},  // a mainnet-like difficulty
    {0x1b0404cb, {100}, 0x1b02addc, 0x1b02addc},  // faster blocks: harder
    {0x1e0fffff, {30, 900, -40, 2000, 150, 7, 600}, 0x1e0fffff, 0x1e0fffff}, // out-of-order and long gaps
    {0x1d00ffff, {150, 1, 1200, 60}, 0x1d01ea9a, 0x1d01ea9a},
};
} // namespace

BOOST_AUTO_TEST_CASE(lwma_matches_big_integer_reference)
{
    for (const Case& c : CASES) {
        std::vector<CBlockIndex> blocks(300);
        MakeChain(blocks, c.bits, c.steps);
        BOOST_CHECK_EQUAL(NextBits(blocks.back(), NEVER), c.before_fix);
        BOOST_CHECK_EQUAL(NextBits(blocks.back(), /*fix_height=*/0), c.with_fix);
    }
}

BOOST_AUTO_TEST_CASE(lwma_fix_activation_height)
{
    std::vector<CBlockIndex> blocks(300);
    MakeChain(blocks, POW_LIMIT_BITS, {600});
    // The fix applies from the block at LWMAFixHeight on: here the next block is 300.
    BOOST_CHECK_EQUAL(NextBits(blocks.back(), /*fix_height=*/299), POW_LIMIT_BITS);
    BOOST_CHECK_EQUAL(NextBits(blocks.back(), /*fix_height=*/300), POW_LIMIT_BITS);
    BOOST_CHECK_EQUAL(NextBits(blocks.back(), /*fix_height=*/301), 0x1e02e179U);
}

BOOST_AUTO_TEST_CASE(lwma_fix_only_changes_overflows)
{
    // Random windows: the fix either changes nothing, or gives the minimum difficulty. Above about
    // 1.57 x the minimum difficulty, an overflow is impossible and the fix never changes anything.
    FastRandomContext rng{/*fDeterministic=*/true};
    const arith_uint256 pow_limit{UintToArith256(CChainParams::Main()->GetConsensus().powLimit)};
    for (int round{0}; round < 200; ++round) {
        const bool low_difficulty{round % 2 == 0};
        std::vector<CBlockIndex> blocks(300);
        MakeChain(blocks, POW_LIMIT_BITS, {150});
        int64_t time{blocks[0].nTime};
        for (size_t i{1}; i < blocks.size(); ++i) {
            time += int64_t(rng.randrange(1200)) - 100;
            blocks[i].nTime = time;
            arith_uint256 target{pow_limit};
            target /= low_difficulty ? 1 + rng.randrange(2) : 2 + rng.randrange(1000);
            blocks[i].nBits = target.GetCompact();
        }
        const uint32_t before{NextBits(blocks.back(), NEVER)};
        const uint32_t with_fix{NextBits(blocks.back(), /*fix_height=*/0)};
        if (low_difficulty) {
            BOOST_CHECK(with_fix == before || with_fix == POW_LIMIT_BITS);
        } else {
            BOOST_CHECK_EQUAL(with_fix, before);
        }
    }
}

BOOST_AUTO_TEST_CASE(lwma_overflow_gives_more_than_pow_limit)
{
    // The fix returns powLimit for any product past 2^256, because such a product divided by k is
    // more than powLimit. That holds for these parameters, and must still hold if they change.
    for (const ChainType chain : {ChainType::MAIN, ChainType::TESTNET, ChainType::TESTNET4, ChainType::SIGNET, ChainType::REGTEST}) {
        const auto chain_params{CreateChainParams(*m_node.args, chain)};
        const Consensus::Params& params{chain_params->GetConsensus()};
        if (params.fPowNoRetargeting) continue; // no LWMA on this network
        const int64_t k{LWMA_WINDOW * (LWMA_WINDOW + 1) * params.nPowTargetSpacing / 2};
        BOOST_CHECK(UintToArith256(params.powLimit) <= (~arith_uint256{0}) / arith_uint256{static_cast<uint64_t>(k)});
    }
}

BOOST_AUTO_TEST_CASE(lwma_fix_height_on_mainnet)
{
    // Mainnet was at height 154,344 when the fix was written: its activation must be after that, so
    // that every block already mined keeps the rule it was mined with.
    BOOST_CHECK_GT(CChainParams::Main()->GetConsensus().LWMAFixHeight, 154'344);
    for (const ChainType chain : {ChainType::TESTNET, ChainType::TESTNET4, ChainType::SIGNET, ChainType::REGTEST}) {
        BOOST_CHECK_EQUAL(CreateChainParams(*m_node.args, chain)->GetConsensus().LWMAFixHeight, 0);
    }
}

BOOST_AUTO_TEST_SUITE_END()
