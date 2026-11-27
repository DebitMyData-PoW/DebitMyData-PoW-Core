// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <pow.h>

#include <arith_uint256.h>
#include <chain.h>
#include <primitives/block.h>
#include <uint256.h>
#include <util/check.h>

unsigned int GetNextWorkRequired(const CBlockIndex* pindexLast, const CBlockHeader *pblock, const Consensus::Params& params)
{
    assert(pindexLast != nullptr);
    unsigned int nProofOfWorkLimit = UintToArith256(params.powLimit).GetCompact();

    // Regtest: maintain fixed difficulty, including after LWMA activation.
    if (params.fPowNoRetargeting) {
        return pindexLast->nBits;
    }

    // LWMA difficulty adjustment.
    if (static_cast<uint32_t>(pindexLast->nHeight + 1) >= params.LWMAHeight) {
        // Testnet: permit minimum difficulty after a long block interval.
        if (params.fPowAllowMinDifficultyBlocks &&
            pblock->GetBlockTime() > pindexLast->GetBlockTime() + params.nPowTargetSpacing * 2) {
            return nProofOfWorkLimit;
        }
        return LwmaCalculateNextWorkRequired(pindexLast, params);
    } else {
      // Only change once per difficulty adjustment interval
      if ((pindexLast->nHeight+1) % params.DifficultyAdjustmentInterval() != 0)
      {
          if (params.fPowAllowMinDifficultyBlocks)
          {
              // Special difficulty rule for testnet:
              // If the new block's timestamp exceeds twice the target spacing,
              // then it MUST be a min-difficulty block.
              if (pblock->GetBlockTime() > pindexLast->GetBlockTime() + params.nPowTargetSpacing*2)
                  return nProofOfWorkLimit;
              else
              {
                  // Return the last non-special-min-difficulty-rules-block
                  const CBlockIndex* pindex = pindexLast;
                  while (pindex->pprev && pindex->nHeight % params.DifficultyAdjustmentInterval() != 0 && pindex->nBits == nProofOfWorkLimit)
                      pindex = pindex->pprev;
                  return pindex->nBits;
              }
          }
          return pindexLast->nBits;
      }

      // Go back one legacy difficulty adjustment interval.
      int nHeightFirst = pindexLast->nHeight - (params.DifficultyAdjustmentInterval()-1);
      assert(nHeightFirst >= 0);
      const CBlockIndex* pindexFirst = pindexLast->GetAncestor(nHeightFirst);
      assert(pindexFirst);

      return CalculateNextWorkRequired(pindexLast, pindexFirst->GetBlockTime(), params);
    }
}


// LWMA-3 (Linear Weighted Moving Average) difficulty adjustment
// Original version from several developers, LWMA history: https://github.com/zawy12/difficulty-algorithms/issues/24
// This is a modified version for safe fork activation and early-height handling
unsigned int LwmaCalculateNextWorkRequired(const CBlockIndex* pindexLast, const Consensus::Params& params)
{
    const int64_t T = params.nPowTargetSpacing;
    const int64_t N_full = 60;
    const int64_t height = pindexLast->nHeight;
    const arith_uint256 powLimit = UintToArith256(params.powLimit);

    int64_t N = std::min<int64_t>(N_full, height);
    if (N <= 0) return powLimit.GetCompact();
    const int64_t k = N * (N + 1) * T / 2;

    arith_uint256 sumTarget, nextTarget;
    int64_t thisTimestamp, previousTimestamp;
    int64_t t = 0, j = 0;

    const CBlockIndex* blockPreviousTimestamp = pindexLast->GetAncestor(height - N);
    previousTimestamp = blockPreviousTimestamp->GetBlockTime();

    // If LWMA starts at 120, the transition block is 119.
    const CBlockIndex* pindexTransition = nullptr;
    arith_uint256 transitionTarget;
    
    // We safeguard against looking for a block that doesn't exist (e.g. if height is very low)
    if (params.LWMAHeight > 0 && height >= params.LWMAHeight - 1) {
         pindexTransition = pindexLast->GetAncestor(params.LWMAHeight - 1);
         if (pindexTransition) {
             transitionTarget.SetCompact(pindexTransition->nBits);
         }
    }

    // Testnet only (fPowAllowMinDifficultyBlocks): a block mined under the
    // min-difficulty rule carries powLimit in nBits, which says nothing about
    // the network's hashrate. Averaging it in would make the following blocks
    // far easier, so the most recent normal target is used in its place.
    // If no normal block exists within N_full blocks before the window, the
    // network has been running on min-difficulty blocks for a long time and
    // powLimit is used as the reference.
    const bool skipMinDifficultyBlocks = params.fPowAllowMinDifficultyBlocks;
    const unsigned int nPowLimitCompact = powLimit.GetCompact();
    const auto isMinDifficultyBlock = [&](const CBlockIndex* pindex) {
        if (!pindex->pprev ||
            pindex->nBits != nPowLimitCompact ||
            pindex->GetBlockTime() <= pindex->pprev->GetBlockTime() + T * 2) {
            return false;
        }
        // Before LWMA, the legacy rule never applies min difficulty at a retarget block.
        return static_cast<int64_t>(pindex->nHeight) >= static_cast<int64_t>(params.LWMAHeight) ||
               pindex->nHeight % params.DifficultyAdjustmentInterval() != 0;
    };

    if (skipMinDifficultyBlocks && pindexTransition && isMinDifficultyBlock(pindexTransition)) {
        const CBlockIndex* pindex = pindexTransition->pprev;
        while (pindex && isMinDifficultyBlock(pindex)) {
            pindex = pindex->pprev;
        }
        if (pindex) {
            transitionTarget.SetCompact(pindex->nBits);
        }
    }

    arith_uint256 lastNormalTarget = powLimit;
    if (skipMinDifficultyBlocks) {
        const CBlockIndex* pindex = blockPreviousTimestamp;
        for (int64_t steps = 0; pindex != nullptr && steps < N_full; ++steps, pindex = pindex->pprev) {
            if (!isMinDifficultyBlock(pindex)) {
                lastNormalTarget.SetCompact(pindex->nBits);
                break;
            }
        }
    }

    // Loop through N most recent blocks.
    for (int64_t i = height - N + 1; i <= height; i++) {
        const CBlockIndex* block = pindexLast->GetAncestor(i);
        thisTimestamp = std::max<int64_t>(block->GetBlockTime(), previousTimestamp + 1);

        int64_t solvetime = std::min<int64_t>(6 * T, thisTimestamp - previousTimestamp);
        previousTimestamp = thisTimestamp;

        j++;
        t += solvetime * j; // Weighted solvetime sum.
        
        arith_uint256 target;

        if (i < params.LWMAHeight && pindexTransition != nullptr) {
            target = transitionTarget;
            if (skipMinDifficultyBlocks) {
                lastNormalTarget = transitionTarget;
            }
        } else {
            target.SetCompact(block->nBits);
            if (skipMinDifficultyBlocks) {
                if (isMinDifficultyBlock(block)) {
                    target = lastNormalTarget;
                } else {
                    lastNormalTarget = target;
                }
            }
        }

        //sumTarget += target / N;
	sumTarget += target;
    }
    //nextTarget = (sumTarget * t) / k;
    nextTarget = (sumTarget / N);
    // nextTarget * t may not fit in 256 bits when the average target is close to powLimit and the
    // blocks were slow. From LWMAFixHeight on, that case gives powLimit, its true result: the
    // product divided by k is then more than powLimit (lwma_tests checks it for every network).
    // Before LWMAFixHeight, the product wraps around as it always did, so that the blocks already
    // in the chain stay valid.
    if (height + 1 >= params.LWMAFixHeight && nextTarget > (~arith_uint256{0}) / arith_uint256{static_cast<uint64_t>(t)}) {
        nextTarget = powLimit;
    } else {
        nextTarget *= t;
        nextTarget /= k;
    }

    if (nextTarget > powLimit) { nextTarget = powLimit; }

    return nextTarget.GetCompact();
}

unsigned int CalculateNextWorkRequired(const CBlockIndex* pindexLast, int64_t nFirstBlockTime, const Consensus::Params& params)
{
    if (params.fPowNoRetargeting)
        return pindexLast->nBits;

    // Limit adjustment step
    int64_t nActualTimespan = pindexLast->GetBlockTime() - nFirstBlockTime;
    if (nActualTimespan < params.nPowTargetTimespan/4)
        nActualTimespan = params.nPowTargetTimespan/4;
    if (nActualTimespan > params.nPowTargetTimespan*4)
        nActualTimespan = params.nPowTargetTimespan*4;

    // Retarget
    const arith_uint256 bnPowLimit = UintToArith256(params.powLimit);
    arith_uint256 bnNew;

    // Special difficulty rule for Testnet4
    if (params.enforce_BIP94) {
        // Here we use the first block of the difficulty period. This way
        // the real difficulty is always preserved in the first block as
        // it is not allowed to use the min-difficulty exception.
        int nHeightFirst = pindexLast->nHeight - (params.DifficultyAdjustmentInterval()-1);
        const CBlockIndex* pindexFirst = pindexLast->GetAncestor(nHeightFirst);
        bnNew.SetCompact(pindexFirst->nBits);
    } else {
        bnNew.SetCompact(pindexLast->nBits);
    }

    bnNew *= nActualTimespan;
    bnNew /= params.nPowTargetTimespan;

    if (bnNew > bnPowLimit)
        bnNew = bnPowLimit;

    return bnNew.GetCompact();
}

// Check that on difficulty adjustments, the new difficulty does not increase
// or decrease beyond the permitted limits.
bool PermittedDifficultyTransition(const Consensus::Params& params, int64_t height, uint32_t old_nbits, uint32_t new_nbits)
{
    if (height + 1 >= static_cast<int64_t>(params.LWMAHeight)) return true;

    if (params.fPowAllowMinDifficultyBlocks) return true;

    if (height % params.DifficultyAdjustmentInterval() == 0) {
        int64_t smallest_timespan = params.nPowTargetTimespan/4;
        int64_t largest_timespan = params.nPowTargetTimespan*4;

        const arith_uint256 pow_limit = UintToArith256(params.powLimit);
        arith_uint256 observed_new_target;
        observed_new_target.SetCompact(new_nbits);

        // Calculate the largest difficulty value possible:
        arith_uint256 largest_difficulty_target;
        largest_difficulty_target.SetCompact(old_nbits);
        largest_difficulty_target *= largest_timespan;
        largest_difficulty_target /= params.nPowTargetTimespan;

        if (largest_difficulty_target > pow_limit) {
            largest_difficulty_target = pow_limit;
        }

        // Round and then compare this new calculated value to what is
        // observed.
        arith_uint256 maximum_new_target;
        maximum_new_target.SetCompact(largest_difficulty_target.GetCompact());
        if (maximum_new_target < observed_new_target) return false;

        // Calculate the smallest difficulty value possible:
        arith_uint256 smallest_difficulty_target;
        smallest_difficulty_target.SetCompact(old_nbits);
        smallest_difficulty_target *= smallest_timespan;
        smallest_difficulty_target /= params.nPowTargetTimespan;

        if (smallest_difficulty_target > pow_limit) {
            smallest_difficulty_target = pow_limit;
        }

        // Round and then compare this new calculated value to what is
        // observed.
        arith_uint256 minimum_new_target;
        minimum_new_target.SetCompact(smallest_difficulty_target.GetCompact());
        if (minimum_new_target > observed_new_target) return false;
    } else if (old_nbits != new_nbits) {
        return false;
    }
    return true;
}

// Bypasses the actual proof of work check during fuzz testing with a simplified validation checking whether
// the most significant bit of the last byte of the hash is set.
bool CheckProofOfWork(uint256 hash, unsigned int nBits, const Consensus::Params& params)
{
    if (EnableFuzzDeterminism()) return (hash.data()[31] & 0x80) == 0;
    return CheckProofOfWorkImpl(hash, nBits, params);
}

std::optional<arith_uint256> DeriveTarget(unsigned int nBits, const uint256 pow_limit)
{
    bool fNegative;
    bool fOverflow;
    arith_uint256 bnTarget;

    bnTarget.SetCompact(nBits, &fNegative, &fOverflow);

    // Check range
    if (fNegative || bnTarget == 0 || fOverflow || bnTarget > UintToArith256(pow_limit))
        return {};

    return bnTarget;
}

bool CheckProofOfWorkImpl(uint256 hash, unsigned int nBits, const Consensus::Params& params)
{
    auto bnTarget{DeriveTarget(nBits, params.powLimit)};
    if (!bnTarget) return false;

    // Check proof of work matches claimed amount
    if (UintToArith256(hash) > bnTarget)
        return false;

    return true;
}
