// Copyright (c) 2024-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef DEBITMYDATA_KERNEL_WARNING_H
#define DEBITMYDATA_KERNEL_WARNING_H

namespace kernel {
enum class Warning {
    UNKNOWN_NEW_RULES_ACTIVATED,
    LARGE_WORK_INVALID_CHAIN,
    DEEP_REORG_REFUSED,
};
} // namespace kernel
#endif // DEBITMYDATA_KERNEL_WARNING_H
