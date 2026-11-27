// Copyright (c) 2022-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#define DEBITMYDATAKERNEL_BUILD

#include <kernel/debitmydatakernel.h>

#include <chain.h>
#include <coins.h>
#include <consensus/tx_check.h>
#include <consensus/validation.h>
#include <dbwrapper.h>
#include <kernel/caches.h>
#include <kernel/chainparams.h>
#include <kernel/checks.h>
#include <kernel/context.h>
#include <kernel/notifications_interface.h>
#include <kernel/warning.h>
#include <logging.h>
#include <node/blockstorage.h>
#include <node/chainstate.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <script/verify_flags.h>
#include <serialize.h>
#include <streams.h>
#include <sync.h>
#include <uint256.h>
#include <undo.h>
#include <util/check.h>
#include <util/fs.h>
#include <util/result.h>
#include <util/signalinterrupt.h>
#include <util/task_runner.h>
#include <util/time.h>
#include <util/translation.h>
#include <validation.h>
#include <validationinterface.h>

#include <cstddef>
#include <cstring>
#include <exception>
#include <functional>
#include <limits>
#include <list>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace Consensus {
struct Params;
} // namespace Consensus

using kernel::ChainstateRole;
using util::ImmediateTaskRunner;

// Define G_TRANSLATION_FUN symbol in libdebitmydatakernel library so users of the
// library aren't required to export this symbol
extern const TranslateFn G_TRANSLATION_FUN{nullptr};

static const kernel::Context dmdk_context_static{};

namespace {

bool is_valid_flag_combination(script_verify_flags flags)
{
    if (flags & SCRIPT_VERIFY_CLEANSTACK && ~flags & (SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS)) return false;
    if (flags & SCRIPT_VERIFY_WITNESS && ~flags & SCRIPT_VERIFY_P2SH) return false;
    return true;
}

class WriterStream
{
private:
    dmdk_WriteBytes m_writer;
    void* m_user_data;

public:
    WriterStream(dmdk_WriteBytes writer, void* user_data)
        : m_writer{writer}, m_user_data{user_data} {}

    //
    // Stream subset
    //
    void write(std::span<const std::byte> src)
    {
        if (m_writer(src.data(), src.size(), m_user_data) != 0) {
            throw std::runtime_error("Failed to write serialization data");
        }
    }

    template <typename T>
    WriterStream& operator<<(const T& obj)
    {
        ::Serialize(*this, obj);
        return *this;
    }
};

template <typename C, typename CPP>
struct Handle {
    static C* ref(CPP* cpp_type)
    {
        return reinterpret_cast<C*>(cpp_type);
    }

    static const C* ref(const CPP* cpp_type)
    {
        return reinterpret_cast<const C*>(cpp_type);
    }

    template <typename... Args>
    static C* create(Args&&... args)
    {
        auto cpp_obj{std::make_unique<CPP>(std::forward<Args>(args)...)};
        return ref(cpp_obj.release());
    }

    static C* copy(const C* ptr)
    {
        auto cpp_obj{std::make_unique<CPP>(get(ptr))};
        return ref(cpp_obj.release());
    }

    static const CPP& get(const C* ptr)
    {
        return *reinterpret_cast<const CPP*>(ptr);
    }

    static CPP& get(C* ptr)
    {
        return *reinterpret_cast<CPP*>(ptr);
    }

    static void operator delete(void* ptr)
    {
        delete reinterpret_cast<CPP*>(ptr);
    }
};

} // namespace

struct dmdk_BlockTreeEntry: Handle<dmdk_BlockTreeEntry, CBlockIndex> {};
struct dmdk_Block : Handle<dmdk_Block, std::shared_ptr<const CBlock>> {};
struct dmdk_BlockValidationState : Handle<dmdk_BlockValidationState, BlockValidationState> {};
struct dmdk_TxValidationState : Handle<dmdk_TxValidationState, TxValidationState> {};

namespace {

BCLog::Level get_bclog_level(dmdk_LogLevel level)
{
    switch (level) {
    case dmdk_LogLevel_INFO: {
        return BCLog::Level::Info;
    }
    case dmdk_LogLevel_DEBUG: {
        return BCLog::Level::Debug;
    }
    case dmdk_LogLevel_TRACE: {
        return BCLog::Level::Trace;
    }
    }
    assert(false);
}

BCLog::LogFlags get_bclog_flag(dmdk_LogCategory category)
{
    switch (category) {
    case dmdk_LogCategory_BENCH: {
        return BCLog::LogFlags::BENCH;
    }
    case dmdk_LogCategory_BLOCKSTORAGE: {
        return BCLog::LogFlags::BLOCKSTORAGE;
    }
    case dmdk_LogCategory_COINDB: {
        return BCLog::LogFlags::COINDB;
    }
    case dmdk_LogCategory_LEVELDB: {
        return BCLog::LogFlags::LEVELDB;
    }
    case dmdk_LogCategory_MEMPOOL: {
        return BCLog::LogFlags::MEMPOOL;
    }
    case dmdk_LogCategory_PRUNE: {
        return BCLog::LogFlags::PRUNE;
    }
    case dmdk_LogCategory_RAND: {
        return BCLog::LogFlags::RAND;
    }
    case dmdk_LogCategory_REINDEX: {
        return BCLog::LogFlags::REINDEX;
    }
    case dmdk_LogCategory_VALIDATION: {
        return BCLog::LogFlags::VALIDATION;
    }
    case dmdk_LogCategory_KERNEL: {
        return BCLog::LogFlags::KERNEL;
    }
    case dmdk_LogCategory_ALL: {
        return BCLog::LogFlags::ALL;
    }
    }
    assert(false);
}

dmdk_SynchronizationState cast_state(SynchronizationState state)
{
    switch (state) {
    case SynchronizationState::INIT_REINDEX:
        return dmdk_SynchronizationState_INIT_REINDEX;
    case SynchronizationState::INIT_DOWNLOAD:
        return dmdk_SynchronizationState_INIT_DOWNLOAD;
    case SynchronizationState::POST_INIT:
        return dmdk_SynchronizationState_POST_INIT;
    } // no default case, so the compiler can warn about missing cases
    assert(false);
}

dmdk_Warning cast_dmdk_warning(kernel::Warning warning)
{
    switch (warning) {
    case kernel::Warning::UNKNOWN_NEW_RULES_ACTIVATED:
        return dmdk_Warning_UNKNOWN_NEW_RULES_ACTIVATED;
    case kernel::Warning::LARGE_WORK_INVALID_CHAIN:
        return dmdk_Warning_LARGE_WORK_INVALID_CHAIN;
    case kernel::Warning::DEEP_REORG_REFUSED:
        return dmdk_Warning_DEEP_REORG_REFUSED;
    } // no default case, so the compiler can warn about missing cases
    assert(false);
}

struct LoggingConnection {
    std::unique_ptr<std::list<std::function<void(const std::string&)>>::iterator> m_connection;
    void* m_user_data;
    std::function<void(void* user_data)> m_deleter;

    LoggingConnection(dmdk_LogCallback callback, void* user_data, dmdk_DestroyCallback user_data_destroy_callback)
    {
        LOCK(cs_main);

        auto connection{LogInstance().PushBackCallback([callback, user_data](const std::string& str) { callback(user_data, str.c_str(), str.length()); })};

        // Only start logging if we just added the connection.
        if (LogInstance().NumConnections() == 1 && !LogInstance().StartLogging()) {
            LogError("Logger start failed.");
            LogInstance().DeleteCallback(connection);
            if (user_data && user_data_destroy_callback) {
                user_data_destroy_callback(user_data);
            }
            throw std::runtime_error("Failed to start logging");
        }

        m_connection = std::make_unique<std::list<std::function<void(const std::string&)>>::iterator>(connection);
        m_user_data = user_data;
        m_deleter = user_data_destroy_callback;

        LogDebug(BCLog::KERNEL, "Logger connected.");
    }

    ~LoggingConnection()
    {
        LOCK(cs_main);
        LogDebug(BCLog::KERNEL, "Logger disconnecting.");

        // Switch back to buffering by calling DisconnectTestLogger if the
        // connection that we are about to remove is the last one.
        if (LogInstance().NumConnections() == 1) {
            LogInstance().DisconnectTestLogger();
        } else {
            LogInstance().DeleteCallback(*m_connection);
        }

        m_connection.reset();
        if (m_user_data && m_deleter) {
            m_deleter(m_user_data);
        }
    }
};

class KernelNotifications final : public kernel::Notifications
{
private:
    dmdk_NotificationInterfaceCallbacks m_cbs;

public:
    KernelNotifications(dmdk_NotificationInterfaceCallbacks cbs)
        : m_cbs{cbs}
    {
    }

    ~KernelNotifications()
    {
        if (m_cbs.user_data && m_cbs.user_data_destroy) {
            m_cbs.user_data_destroy(m_cbs.user_data);
        }
        m_cbs.user_data_destroy = nullptr;
        m_cbs.user_data = nullptr;
    }

    kernel::InterruptResult blockTip(SynchronizationState state, const CBlockIndex& index, double verification_progress) override
    {
        if (m_cbs.block_tip) m_cbs.block_tip(m_cbs.user_data, cast_state(state), dmdk_BlockTreeEntry::ref(&index), verification_progress);
        return {};
    }
    void headerTip(SynchronizationState state, int64_t height, int64_t timestamp, bool presync) override
    {
        if (m_cbs.header_tip) m_cbs.header_tip(m_cbs.user_data, cast_state(state), height, timestamp, presync ? 1 : 0);
    }
    void progress(const bilingual_str& title, int progress_percent, bool resume_possible) override
    {
        if (m_cbs.progress) m_cbs.progress(m_cbs.user_data, title.original.c_str(), title.original.length(), progress_percent, resume_possible ? 1 : 0);
    }
    void warningSet(kernel::Warning id, const bilingual_str& message) override
    {
        if (m_cbs.warning_set) m_cbs.warning_set(m_cbs.user_data, cast_dmdk_warning(id), message.original.c_str(), message.original.length());
    }
    void warningUnset(kernel::Warning id) override
    {
        if (m_cbs.warning_unset) m_cbs.warning_unset(m_cbs.user_data, cast_dmdk_warning(id));
    }
    void flushError(const bilingual_str& message) override
    {
        if (m_cbs.flush_error) m_cbs.flush_error(m_cbs.user_data, message.original.c_str(), message.original.length());
    }
    void fatalError(const bilingual_str& message) override
    {
        if (m_cbs.fatal_error) m_cbs.fatal_error(m_cbs.user_data, message.original.c_str(), message.original.length());
    }
};

class KernelValidationInterface final : public CValidationInterface
{
public:
    dmdk_ValidationInterfaceCallbacks m_cbs;

    explicit KernelValidationInterface(const dmdk_ValidationInterfaceCallbacks vi_cbs) : m_cbs{vi_cbs} {}

    ~KernelValidationInterface()
    {
        if (m_cbs.user_data && m_cbs.user_data_destroy) {
            m_cbs.user_data_destroy(m_cbs.user_data);
        }
        m_cbs.user_data = nullptr;
        m_cbs.user_data_destroy = nullptr;
    }

protected:
    void BlockChecked(const std::shared_ptr<const CBlock>& block, const BlockValidationState& stateIn) override
    {
        if (m_cbs.block_checked) {
            m_cbs.block_checked(m_cbs.user_data,
                                dmdk_Block::copy(dmdk_Block::ref(&block)),
                                dmdk_BlockValidationState::ref(&stateIn));
        }
    }

    void NewPoWValidBlock(const CBlockIndex* pindex, const std::shared_ptr<const CBlock>& block) override
    {
        if (m_cbs.pow_valid_block) {
            m_cbs.pow_valid_block(m_cbs.user_data,
                                  dmdk_Block::copy(dmdk_Block::ref(&block)),
                                  dmdk_BlockTreeEntry::ref(pindex));
        }
    }

    void BlockConnected(const ChainstateRole& role, const std::shared_ptr<const CBlock>& block, const CBlockIndex* pindex) override
    {
        if (m_cbs.block_connected) {
            m_cbs.block_connected(m_cbs.user_data,
                                  dmdk_Block::copy(dmdk_Block::ref(&block)),
                                  dmdk_BlockTreeEntry::ref(pindex));
        }
    }

    void BlockDisconnected(const std::shared_ptr<const CBlock>& block, const CBlockIndex* pindex) override
    {
        if (m_cbs.block_disconnected) {
            m_cbs.block_disconnected(m_cbs.user_data,
                                     dmdk_Block::copy(dmdk_Block::ref(&block)),
                                     dmdk_BlockTreeEntry::ref(pindex));
        }
    }
};

struct ContextOptions {
    mutable Mutex m_mutex;
    std::unique_ptr<const CChainParams> m_chainparams GUARDED_BY(m_mutex);
    std::shared_ptr<KernelNotifications> m_notifications GUARDED_BY(m_mutex);
    std::shared_ptr<KernelValidationInterface> m_validation_interface GUARDED_BY(m_mutex);
};

class Context
{
public:
    std::unique_ptr<kernel::Context> m_context;

    std::shared_ptr<KernelNotifications> m_notifications;

    std::unique_ptr<util::SignalInterrupt> m_interrupt;

    std::unique_ptr<ValidationSignals> m_signals;

    std::unique_ptr<const CChainParams> m_chainparams;

    std::shared_ptr<KernelValidationInterface> m_validation_interface;

    Context(const ContextOptions* options, bool& sane)
        : m_context{std::make_unique<kernel::Context>()},
          m_interrupt{std::make_unique<util::SignalInterrupt>()}
    {
        if (options) {
            LOCK(options->m_mutex);
            if (options->m_chainparams) {
                m_chainparams = std::make_unique<const CChainParams>(*options->m_chainparams);
            }
            if (options->m_notifications) {
                m_notifications = options->m_notifications;
            }
            if (options->m_validation_interface) {
                m_signals = std::make_unique<ValidationSignals>(std::make_unique<ImmediateTaskRunner>());
                m_validation_interface = options->m_validation_interface;
                m_signals->RegisterSharedValidationInterface(m_validation_interface);
            }
        }

        if (!m_chainparams) {
            m_chainparams = CChainParams::Main();
        }
        if (!m_notifications) {
            m_notifications = std::make_shared<KernelNotifications>(dmdk_NotificationInterfaceCallbacks{
                nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr});
        }

        if (!kernel::SanityChecks(*m_context)) {
            sane = false;
        }
    }

    ~Context()
    {
        if (m_signals) {
            m_signals->UnregisterSharedValidationInterface(m_validation_interface);
        }
    }
};

//! Helper struct to wrap the ChainstateManager-related Options
struct ChainstateManagerOptions {
    mutable Mutex m_mutex;
    ChainstateManager::Options m_chainman_options GUARDED_BY(m_mutex);
    node::BlockManager::Options m_blockman_options GUARDED_BY(m_mutex);
    std::shared_ptr<const Context> m_context;
    node::ChainstateLoadOptions m_chainstate_load_options GUARDED_BY(m_mutex);
    uint64_t m_db_cache_bytes GUARDED_BY(m_mutex){DEFAULT_KERNEL_CACHE};

    ChainstateManagerOptions(const std::shared_ptr<const Context>& context, const fs::path& data_dir, const fs::path& blocks_dir)
        : m_chainman_options{ChainstateManager::Options{
              .chainparams = *context->m_chainparams,
              .datadir = data_dir,
              .notifications = *context->m_notifications,
              .signals = context->m_signals.get()}},
          m_blockman_options{node::BlockManager::Options{
              .chainparams = *context->m_chainparams,
              .blocks_dir = blocks_dir,
              .notifications = *context->m_notifications,
              .block_tree_db_params = DBParams{
                  .path = data_dir / "blocks" / "index",
                  .cache_bytes = kernel::CacheSizes{DEFAULT_KERNEL_CACHE}.block_tree_db,
              }}},
          m_context{context}, m_chainstate_load_options{node::ChainstateLoadOptions{}}
    {
    }
};

struct ChainMan {
    std::unique_ptr<ChainstateManager> m_chainman;
    std::shared_ptr<const Context> m_context;

    ChainMan(std::unique_ptr<ChainstateManager> chainman, std::shared_ptr<const Context> context)
        : m_chainman(std::move(chainman)), m_context(std::move(context)) {}
};

} // namespace

struct dmdk_Transaction : Handle<dmdk_Transaction, std::shared_ptr<const CTransaction>> {};
struct dmdk_TransactionOutput : Handle<dmdk_TransactionOutput, CTxOut> {};
struct dmdk_ScriptPubkey : Handle<dmdk_ScriptPubkey, CScript> {};
struct dmdk_LoggingConnection : Handle<dmdk_LoggingConnection, LoggingConnection> {};
struct dmdk_ContextOptions : Handle<dmdk_ContextOptions, ContextOptions> {};
struct dmdk_Context : Handle<dmdk_Context, std::shared_ptr<const Context>> {};
struct dmdk_ChainParameters : Handle<dmdk_ChainParameters, CChainParams> {};
struct dmdk_ChainstateManagerOptions : Handle<dmdk_ChainstateManagerOptions, ChainstateManagerOptions> {};
struct dmdk_ChainstateManager : Handle<dmdk_ChainstateManager, ChainMan> {};
struct dmdk_Chain : Handle<dmdk_Chain, CChain> {};
struct dmdk_BlockSpentOutputs : Handle<dmdk_BlockSpentOutputs, std::shared_ptr<CBlockUndo>> {};
struct dmdk_TransactionSpentOutputs : Handle<dmdk_TransactionSpentOutputs, CTxUndo> {};
struct dmdk_Coin : Handle<dmdk_Coin, Coin> {};
struct dmdk_BlockHash : Handle<dmdk_BlockHash, uint256> {};
struct dmdk_TransactionInput : Handle<dmdk_TransactionInput, CTxIn> {};
struct dmdk_WitnessStack : Handle<dmdk_WitnessStack, CScriptWitness> {};
struct dmdk_TransactionOutPoint: Handle<dmdk_TransactionOutPoint, COutPoint> {};
struct dmdk_Txid: Handle<dmdk_Txid, Txid> {};
struct dmdk_PrecomputedTransactionData : Handle<dmdk_PrecomputedTransactionData, PrecomputedTransactionData> {};
struct dmdk_BlockHeader: Handle<dmdk_BlockHeader, CBlockHeader> {};
struct dmdk_ConsensusParams: Handle<dmdk_ConsensusParams, Consensus::Params> {};

dmdk_Transaction* dmdk_transaction_create(const void* raw_transaction, size_t raw_transaction_len)
{
    assert(raw_transaction != nullptr || raw_transaction_len == 0);
    try {
        SpanReader stream{std::span{reinterpret_cast<const std::byte*>(raw_transaction), raw_transaction_len}};
        return dmdk_Transaction::create(std::make_shared<const CTransaction>(deserialize, TX_WITH_WITNESS, stream));
    } catch (...) {
        return nullptr;
    }
}

size_t dmdk_transaction_count_outputs(const dmdk_Transaction* transaction)
{
    return dmdk_Transaction::get(transaction)->vout.size();
}

const dmdk_TransactionOutput* dmdk_transaction_get_output_at(const dmdk_Transaction* transaction, size_t output_index)
{
    const CTransaction& tx = *dmdk_Transaction::get(transaction);
    assert(output_index < tx.vout.size());
    return dmdk_TransactionOutput::ref(&tx.vout[output_index]);
}

size_t dmdk_transaction_count_inputs(const dmdk_Transaction* transaction)
{
    return dmdk_Transaction::get(transaction)->vin.size();
}

const dmdk_TransactionInput* dmdk_transaction_get_input_at(const dmdk_Transaction* transaction, size_t input_index)
{
    assert(input_index < dmdk_Transaction::get(transaction)->vin.size());
    return dmdk_TransactionInput::ref(&dmdk_Transaction::get(transaction)->vin[input_index]);
}

uint32_t dmdk_transaction_get_locktime(const dmdk_Transaction* transaction)
{
    return dmdk_Transaction::get(transaction)->nLockTime;
}

const dmdk_Txid* dmdk_transaction_get_txid(const dmdk_Transaction* transaction)
{
    return dmdk_Txid::ref(&dmdk_Transaction::get(transaction)->GetHash());
}

dmdk_Transaction* dmdk_transaction_copy(const dmdk_Transaction* transaction)
{
    return dmdk_Transaction::copy(transaction);
}

int dmdk_transaction_to_bytes(const dmdk_Transaction* transaction, dmdk_WriteBytes writer, void* user_data)
{
    try {
        WriterStream ws{writer, user_data};
        ws << TX_WITH_WITNESS(dmdk_Transaction::get(transaction));
        return 0;
    } catch (...) {
        return -1;
    }
}

void dmdk_transaction_destroy(dmdk_Transaction* transaction)
{
    delete transaction;
}

dmdk_ScriptPubkey* dmdk_script_pubkey_create(const void* script_pubkey, size_t script_pubkey_len)
{
    assert(script_pubkey != nullptr || script_pubkey_len == 0);
    auto data = std::span{reinterpret_cast<const uint8_t*>(script_pubkey), script_pubkey_len};
    return dmdk_ScriptPubkey::create(data.begin(), data.end());
}

int dmdk_script_pubkey_to_bytes(const dmdk_ScriptPubkey* script_pubkey_, dmdk_WriteBytes writer, void* user_data)
{
    const auto& script_pubkey{dmdk_ScriptPubkey::get(script_pubkey_)};
    return writer(script_pubkey.data(), script_pubkey.size(), user_data);
}

dmdk_ScriptPubkey* dmdk_script_pubkey_copy(const dmdk_ScriptPubkey* script_pubkey)
{
    return dmdk_ScriptPubkey::copy(script_pubkey);
}

void dmdk_script_pubkey_destroy(dmdk_ScriptPubkey* script_pubkey)
{
    delete script_pubkey;
}

dmdk_TransactionOutput* dmdk_transaction_output_create(const dmdk_ScriptPubkey* script_pubkey, int64_t amount)
{
    return dmdk_TransactionOutput::create(amount, dmdk_ScriptPubkey::get(script_pubkey));
}

dmdk_TransactionOutput* dmdk_transaction_output_copy(const dmdk_TransactionOutput* output)
{
    return dmdk_TransactionOutput::copy(output);
}

const dmdk_ScriptPubkey* dmdk_transaction_output_get_script_pubkey(const dmdk_TransactionOutput* output)
{
    return dmdk_ScriptPubkey::ref(&dmdk_TransactionOutput::get(output).scriptPubKey);
}

int64_t dmdk_transaction_output_get_amount(const dmdk_TransactionOutput* output)
{
    return dmdk_TransactionOutput::get(output).nValue;
}

void dmdk_transaction_output_destroy(dmdk_TransactionOutput* output)
{
    delete output;
}

dmdk_PrecomputedTransactionData* dmdk_precomputed_transaction_data_create(
    const dmdk_Transaction* tx_to,
    const dmdk_TransactionOutput** spent_outputs_, size_t spent_outputs_len)
{
    try {
        const CTransaction& tx{*dmdk_Transaction::get(tx_to)};
        auto txdata{dmdk_PrecomputedTransactionData::create()};
        if (spent_outputs_ != nullptr && spent_outputs_len > 0) {
            assert(spent_outputs_len == tx.vin.size());
            std::vector<CTxOut> spent_outputs;
            spent_outputs.reserve(spent_outputs_len);
            for (size_t i = 0; i < spent_outputs_len; i++) {
                const CTxOut& tx_out{dmdk_TransactionOutput::get(spent_outputs_[i])};
                spent_outputs.push_back(tx_out);
            }
            dmdk_PrecomputedTransactionData::get(txdata).Init(tx, std::move(spent_outputs));
        } else {
            dmdk_PrecomputedTransactionData::get(txdata).Init(tx, {});
        }

        return txdata;
    } catch (...) {
        return nullptr;
    }
}

dmdk_PrecomputedTransactionData* dmdk_precomputed_transaction_data_copy(const dmdk_PrecomputedTransactionData* precomputed_txdata)
{
    return dmdk_PrecomputedTransactionData::copy(precomputed_txdata);
}

void dmdk_precomputed_transaction_data_destroy(dmdk_PrecomputedTransactionData* precomputed_txdata)
{
    delete precomputed_txdata;
}

int dmdk_script_pubkey_verify(const dmdk_ScriptPubkey* script_pubkey,
                              const int64_t amount,
                              const dmdk_Transaction* tx_to,
                              const dmdk_PrecomputedTransactionData* precomputed_txdata,
                              const unsigned int input_index,
                              const dmdk_ScriptVerificationFlags flags,
                              dmdk_ScriptVerifyStatus* status)
{
    // Assert that all specified flags are part of the interface before continuing
    assert((flags & ~dmdk_ScriptVerificationFlags_ALL) == 0);

    if (!is_valid_flag_combination(script_verify_flags::from_int(flags))) {
        if (status) *status = dmdk_ScriptVerifyStatus_ERROR_INVALID_FLAGS_COMBINATION;
        return 0;
    }

    const CTransaction& tx{*dmdk_Transaction::get(tx_to)};
    assert(input_index < tx.vin.size());

    const PrecomputedTransactionData& txdata{precomputed_txdata ? dmdk_PrecomputedTransactionData::get(precomputed_txdata) : PrecomputedTransactionData(tx)};

    if (flags & dmdk_ScriptVerificationFlags_TAPROOT && txdata.m_spent_outputs.empty()) {
        if (status) *status = dmdk_ScriptVerifyStatus_ERROR_SPENT_OUTPUTS_REQUIRED;
        return 0;
    }

    if (status) *status = dmdk_ScriptVerifyStatus_OK;

    bool result = VerifyScript(tx.vin[input_index].scriptSig,
                               dmdk_ScriptPubkey::get(script_pubkey),
                               &tx.vin[input_index].scriptWitness,
                               script_verify_flags::from_int(flags),
                               TransactionSignatureChecker(&tx, input_index, amount, txdata, MissingDataBehavior::FAIL),
                               nullptr);
    return result ? 1 : 0;
}

dmdk_TransactionInput* dmdk_transaction_input_copy(const dmdk_TransactionInput* input)
{
    return dmdk_TransactionInput::copy(input);
}

const dmdk_TransactionOutPoint* dmdk_transaction_input_get_out_point(const dmdk_TransactionInput* input)
{
    return dmdk_TransactionOutPoint::ref(&dmdk_TransactionInput::get(input).prevout);
}

uint32_t dmdk_transaction_input_get_sequence(const dmdk_TransactionInput* input)
{
    return dmdk_TransactionInput::get(input).nSequence;
}

const dmdk_WitnessStack* dmdk_transaction_input_get_witness_stack(const dmdk_TransactionInput* input)
{
    return dmdk_WitnessStack::ref(&dmdk_TransactionInput::get(input).scriptWitness);
}

int dmdk_transaction_input_get_script_sig(const dmdk_TransactionInput* input, dmdk_WriteBytes writer, void* user_data)
{
    const auto& script_sig{dmdk_TransactionInput::get(input).scriptSig};
    return writer(script_sig.data(), script_sig.size(), user_data);
}

void dmdk_transaction_input_destroy(dmdk_TransactionInput* input)
{
    delete input;
}

size_t dmdk_witness_stack_count_items(const dmdk_WitnessStack* witness_stack)
{
    return dmdk_WitnessStack::get(witness_stack).stack.size();
}

int dmdk_witness_stack_get_item_at(const dmdk_WitnessStack* witness_stack, size_t index, dmdk_WriteBytes writer, void* user_data)
{
    const auto& stack{dmdk_WitnessStack::get(witness_stack).stack};
    assert(index < stack.size());
    return writer(stack[index].data(), stack[index].size(), user_data);
}

dmdk_WitnessStack* dmdk_witness_stack_copy(const dmdk_WitnessStack* witness_stack)
{
    return dmdk_WitnessStack::copy(witness_stack);
}

void dmdk_witness_stack_destroy(dmdk_WitnessStack* witness_stack)
{
    delete witness_stack;
}

dmdk_TransactionOutPoint* dmdk_transaction_out_point_copy(const dmdk_TransactionOutPoint* out_point)
{
    return dmdk_TransactionOutPoint::copy(out_point);
}

uint32_t dmdk_transaction_out_point_get_index(const dmdk_TransactionOutPoint* out_point)
{
    return dmdk_TransactionOutPoint::get(out_point).n;
}

const dmdk_Txid* dmdk_transaction_out_point_get_txid(const dmdk_TransactionOutPoint* out_point)
{
    return dmdk_Txid::ref(&dmdk_TransactionOutPoint::get(out_point).hash);
}

void dmdk_transaction_out_point_destroy(dmdk_TransactionOutPoint* out_point)
{
    delete out_point;
}

dmdk_Txid* dmdk_txid_copy(const dmdk_Txid* txid)
{
    return dmdk_Txid::copy(txid);
}

void dmdk_txid_to_bytes(const dmdk_Txid* txid, unsigned char output[32])
{
    std::memcpy(output, dmdk_Txid::get(txid).begin(), 32);
}

int dmdk_txid_equals(const dmdk_Txid* txid1, const dmdk_Txid* txid2)
{
    return dmdk_Txid::get(txid1) == dmdk_Txid::get(txid2);
}

void dmdk_txid_destroy(dmdk_Txid* txid)
{
    delete txid;
}

void dmdk_logging_set_options(const dmdk_LoggingOptions options)
{
    LOCK(cs_main);
    LogInstance().m_log_timestamps = options.log_timestamps;
    LogInstance().m_log_time_micros = options.log_time_micros;
    LogInstance().m_log_threadnames = options.log_threadnames;
    LogInstance().m_log_sourcelocations = options.log_sourcelocations;
    LogInstance().m_always_print_category_level = options.always_print_category_levels;
}

void dmdk_logging_set_level_category(dmdk_LogCategory category, dmdk_LogLevel level)
{
    LOCK(cs_main);
    if (category == dmdk_LogCategory_ALL) {
        LogInstance().SetLogLevel(get_bclog_level(level));
    }

    LogInstance().AddCategoryLogLevel(get_bclog_flag(category), get_bclog_level(level));
}

void dmdk_logging_enable_category(dmdk_LogCategory category)
{
    LogInstance().EnableCategory(get_bclog_flag(category));
}

void dmdk_logging_disable_category(dmdk_LogCategory category)
{
    LogInstance().DisableCategory(get_bclog_flag(category));
}

void dmdk_logging_disable()
{
    LogInstance().DisableLogging();
}

dmdk_LoggingConnection* dmdk_logging_connection_create(dmdk_LogCallback callback, void* user_data, dmdk_DestroyCallback user_data_destroy_callback)
{
    try {
        return dmdk_LoggingConnection::create(callback, user_data, user_data_destroy_callback);
    } catch (const std::exception&) {
        return nullptr;
    }
}

void dmdk_logging_connection_destroy(dmdk_LoggingConnection* connection)
{
    delete connection;
}

dmdk_ChainParameters* dmdk_chain_parameters_create(const dmdk_ChainType chain_type)
{
    switch (chain_type) {
    case dmdk_ChainType_MAINNET: {
        return dmdk_ChainParameters::ref(const_cast<CChainParams*>(CChainParams::Main().release()));
    }
    case dmdk_ChainType_TESTNET: {
        return dmdk_ChainParameters::ref(const_cast<CChainParams*>(CChainParams::TestNet().release()));
    }
    case dmdk_ChainType_TESTNET_4: {
        return dmdk_ChainParameters::ref(const_cast<CChainParams*>(CChainParams::TestNet4().release()));
    }
    case dmdk_ChainType_SIGNET: {
        return dmdk_ChainParameters::ref(const_cast<CChainParams*>(CChainParams::SigNet().release()));
    }
    case dmdk_ChainType_REGTEST: {
        return dmdk_ChainParameters::ref(const_cast<CChainParams*>(CChainParams::RegTest().release()));
    }
    }
    assert(false);
}

dmdk_ChainParameters* dmdk_chain_parameters_create_signet(const void* challenge, size_t challenge_len)
{
    assert(challenge != nullptr || challenge_len == 0);
    const uint8_t* p = static_cast<const uint8_t*>(challenge);
    CChainParams::SigNetOptions options{
        .challenge = std::vector<uint8_t>{p, p + challenge_len},
    };
    return dmdk_ChainParameters::ref(const_cast<CChainParams*>(CChainParams::SigNet(options).release()));
}

dmdk_ChainParameters* dmdk_chain_parameters_copy(const dmdk_ChainParameters* chain_parameters)
{
    return dmdk_ChainParameters::copy(chain_parameters);
}

const dmdk_ConsensusParams* dmdk_chain_parameters_get_consensus_params(const dmdk_ChainParameters* chain_parameters)
{
    return dmdk_ConsensusParams::ref(&dmdk_ChainParameters::get(chain_parameters).GetConsensus());
}

void dmdk_chain_parameters_destroy(dmdk_ChainParameters* chain_parameters)
{
    delete chain_parameters;
}

dmdk_ContextOptions* dmdk_context_options_create()
{
    return dmdk_ContextOptions::create();
}

void dmdk_context_options_set_chainparams(dmdk_ContextOptions* options, const dmdk_ChainParameters* chain_parameters)
{
    // Copy the chainparams, so the caller can free it again
    LOCK(dmdk_ContextOptions::get(options).m_mutex);
    dmdk_ContextOptions::get(options).m_chainparams = std::make_unique<const CChainParams>(dmdk_ChainParameters::get(chain_parameters));
}

void dmdk_context_options_set_notifications(dmdk_ContextOptions* options, dmdk_NotificationInterfaceCallbacks notifications)
{
    // The KernelNotifications are copy-initialized, so the caller can free them again.
    LOCK(dmdk_ContextOptions::get(options).m_mutex);
    dmdk_ContextOptions::get(options).m_notifications = std::make_shared<KernelNotifications>(notifications);
}

void dmdk_context_options_set_validation_interface(dmdk_ContextOptions* options, dmdk_ValidationInterfaceCallbacks vi_cbs)
{
    LOCK(dmdk_ContextOptions::get(options).m_mutex);
    dmdk_ContextOptions::get(options).m_validation_interface = std::make_shared<KernelValidationInterface>(vi_cbs);
}

void dmdk_context_options_destroy(dmdk_ContextOptions* options)
{
    delete options;
}

dmdk_Context* dmdk_context_create(const dmdk_ContextOptions* options)
{
    bool sane{true};
    const ContextOptions* opts = options ? &dmdk_ContextOptions::get(options) : nullptr;
    auto context{std::make_shared<const Context>(opts, sane)};
    if (!sane) {
        LogError("Kernel context sanity check failed.");
        return nullptr;
    }
    return dmdk_Context::create(context);
}

dmdk_Context* dmdk_context_copy(const dmdk_Context* context)
{
    return dmdk_Context::copy(context);
}

int dmdk_context_interrupt(dmdk_Context* context)
{
    return (*dmdk_Context::get(context)->m_interrupt)() ? 0 : -1;
}

void dmdk_context_destroy(dmdk_Context* context)
{
    delete context;
}

const dmdk_BlockTreeEntry* dmdk_block_tree_entry_get_previous(const dmdk_BlockTreeEntry* entry)
{
    if (!dmdk_BlockTreeEntry::get(entry).pprev) {
        LogInfo("Genesis block has no previous.");
        return nullptr;
    }

    return dmdk_BlockTreeEntry::ref(dmdk_BlockTreeEntry::get(entry).pprev);
}

const dmdk_BlockTreeEntry* dmdk_block_tree_entry_get_ancestor(const dmdk_BlockTreeEntry* block_tree_entry, int32_t height)
{
    const auto* ancestor{dmdk_BlockTreeEntry::get(block_tree_entry).GetAncestor(height)};
    assert(ancestor);
    return dmdk_BlockTreeEntry::ref(ancestor);
}

dmdk_BlockValidationState* dmdk_block_validation_state_create()
{
    return dmdk_BlockValidationState::create();
}

dmdk_BlockValidationState* dmdk_block_validation_state_copy(const dmdk_BlockValidationState* state)
{
    return dmdk_BlockValidationState::copy(state);
}

void dmdk_block_validation_state_destroy(dmdk_BlockValidationState* state)
{
    delete state;
}

dmdk_ValidationMode dmdk_block_validation_state_get_validation_mode(const dmdk_BlockValidationState* block_validation_state_)
{
    auto& block_validation_state = dmdk_BlockValidationState::get(block_validation_state_);
    if (block_validation_state.IsValid()) return dmdk_ValidationMode_VALID;
    if (block_validation_state.IsInvalid()) return dmdk_ValidationMode_INVALID;
    return dmdk_ValidationMode_INTERNAL_ERROR;
}

dmdk_BlockValidationResult dmdk_block_validation_state_get_block_validation_result(const dmdk_BlockValidationState* block_validation_state_)
{
    auto& block_validation_state = dmdk_BlockValidationState::get(block_validation_state_);
    switch (block_validation_state.GetResult()) {
    case BlockValidationResult::BLOCK_RESULT_UNSET:
        return dmdk_BlockValidationResult_UNSET;
    case BlockValidationResult::BLOCK_CONSENSUS:
        return dmdk_BlockValidationResult_CONSENSUS;
    case BlockValidationResult::BLOCK_CACHED_INVALID:
        return dmdk_BlockValidationResult_CACHED_INVALID;
    case BlockValidationResult::BLOCK_INVALID_HEADER:
        return dmdk_BlockValidationResult_INVALID_HEADER;
    case BlockValidationResult::BLOCK_MUTATED:
        return dmdk_BlockValidationResult_MUTATED;
    case BlockValidationResult::BLOCK_MISSING_PREV:
        return dmdk_BlockValidationResult_MISSING_PREV;
    case BlockValidationResult::BLOCK_INVALID_PREV:
        return dmdk_BlockValidationResult_INVALID_PREV;
    case BlockValidationResult::BLOCK_TIME_FUTURE:
        return dmdk_BlockValidationResult_TIME_FUTURE;
    case BlockValidationResult::BLOCK_HEADER_LOW_WORK:
        return dmdk_BlockValidationResult_HEADER_LOW_WORK;
    } // no default case, so the compiler can warn about missing cases
    assert(false);
}

dmdk_ChainstateManagerOptions* dmdk_chainstate_manager_options_create(const dmdk_Context* context, const char* data_dir, size_t data_dir_len, const char* blocks_dir, size_t blocks_dir_len)
{
    assert(data_dir != nullptr || data_dir_len == 0);
    assert(blocks_dir != nullptr || blocks_dir_len == 0);
    if (data_dir_len == 0 || blocks_dir_len == 0) {
        LogError("Failed to create chainstate manager options: dir must be non-null and non-empty");
        return nullptr;
    }
    try {
        fs::path abs_data_dir{fs::absolute(fs::PathFromString({data_dir, data_dir_len}))};
        fs::create_directories(abs_data_dir);
        fs::path abs_blocks_dir{fs::absolute(fs::PathFromString({blocks_dir, blocks_dir_len}))};
        fs::create_directories(abs_blocks_dir);
        return dmdk_ChainstateManagerOptions::create(dmdk_Context::get(context), abs_data_dir, abs_blocks_dir);
    } catch (const std::exception& e) {
        LogError("Failed to create chainstate manager options: %s", e.what());
        return nullptr;
    }
}

void dmdk_chainstate_manager_options_set_worker_threads_num(dmdk_ChainstateManagerOptions* opts, int worker_threads)
{
    LOCK(dmdk_ChainstateManagerOptions::get(opts).m_mutex);
    dmdk_ChainstateManagerOptions::get(opts).m_chainman_options.worker_threads_num = worker_threads;
}

int dmdk_chainstate_manager_options_set_database_cache_bytes(dmdk_ChainstateManagerOptions* chainman_opts, uint64_t database_cache_bytes)
{
    if (database_cache_bytes < MIN_DBCACHE_BYTES || database_cache_bytes > MAX_DBCACHE_BYTES) {
        LogError("Failed to set database cache: size is outside the supported range.");
        return -1;
    }

    auto& opts{dmdk_ChainstateManagerOptions::get(chainman_opts)};
    LOCK(opts.m_mutex);
    opts.m_db_cache_bytes = database_cache_bytes;
    opts.m_blockman_options.block_tree_db_params.cache_bytes = kernel::CacheSizes{database_cache_bytes}.block_tree_db;
    return 0;
}

void dmdk_chainstate_manager_options_destroy(dmdk_ChainstateManagerOptions* options)
{
    delete options;
}

int dmdk_chainstate_manager_options_set_wipe_dbs(dmdk_ChainstateManagerOptions* chainman_opts, int wipe_block_tree_db, int wipe_chainstate_db)
{
    if (wipe_block_tree_db == 1 && wipe_chainstate_db != 1) {
        LogError("Wiping the block tree db without also wiping the chainstate db is currently unsupported.");
        return -1;
    }
    auto& opts{dmdk_ChainstateManagerOptions::get(chainman_opts)};
    LOCK(opts.m_mutex);
    opts.m_blockman_options.block_tree_db_params.wipe_data = wipe_block_tree_db == 1;
    opts.m_chainstate_load_options.wipe_chainstate_db = wipe_chainstate_db == 1;
    return 0;
}

void dmdk_chainstate_manager_options_update_block_tree_db_in_memory(
    dmdk_ChainstateManagerOptions* chainman_opts,
    int block_tree_db_in_memory)
{
    auto& opts{dmdk_ChainstateManagerOptions::get(chainman_opts)};
    LOCK(opts.m_mutex);
    opts.m_blockman_options.block_tree_db_params.memory_only = block_tree_db_in_memory == 1;
}

void dmdk_chainstate_manager_options_update_chainstate_db_in_memory(
    dmdk_ChainstateManagerOptions* chainman_opts,
    int chainstate_db_in_memory)
{
    auto& opts{dmdk_ChainstateManagerOptions::get(chainman_opts)};
    LOCK(opts.m_mutex);
    opts.m_chainstate_load_options.coins_db_in_memory = chainstate_db_in_memory == 1;
}

dmdk_ChainstateManager* dmdk_chainstate_manager_create(
    const dmdk_ChainstateManagerOptions* chainman_opts)
{
    auto& opts{dmdk_ChainstateManagerOptions::get(chainman_opts)};
    std::unique_ptr<ChainstateManager> chainman;
    try {
        LOCK(opts.m_mutex);
        chainman = std::make_unique<ChainstateManager>(*opts.m_context->m_interrupt, opts.m_chainman_options, opts.m_blockman_options);
    } catch (const std::exception& e) {
        LogError("Failed to create chainstate manager: %s", e.what());
        return nullptr;
    }

    try {
        const auto chainstate_load_opts{WITH_LOCK(opts.m_mutex, return opts.m_chainstate_load_options)};

        const kernel::CacheSizes cache_sizes{WITH_LOCK(opts.m_mutex, return opts.m_db_cache_bytes)};
        auto [status, chainstate_err]{node::LoadChainstate(*chainman, cache_sizes, chainstate_load_opts)};
        if (status != node::ChainstateLoadStatus::SUCCESS) {
            LogError("Failed to load chain state from your data directory: %s", chainstate_err.original);
            return nullptr;
        }
        std::tie(status, chainstate_err) = node::VerifyLoadedChainstate(*chainman, chainstate_load_opts);
        if (status != node::ChainstateLoadStatus::SUCCESS) {
            LogError("Failed to verify loaded chain state from your datadir: %s", chainstate_err.original);
            return nullptr;
        }
        if (auto result = chainman->ActivateBestChains(); !result) {
            LogError("%s", util::ErrorString(result).original);
            return nullptr;
        }
    } catch (const std::exception& e) {
        LogError("Failed to load chainstate: %s", e.what());
        return nullptr;
    }

    return dmdk_ChainstateManager::create(std::move(chainman), opts.m_context);
}

const dmdk_BlockTreeEntry* dmdk_chainstate_manager_get_block_tree_entry_by_hash(const dmdk_ChainstateManager* chainman, const dmdk_BlockHash* block_hash)
{
    auto block_index = WITH_LOCK(dmdk_ChainstateManager::get(chainman).m_chainman->GetMutex(),
                                 return dmdk_ChainstateManager::get(chainman).m_chainman->m_blockman.LookupBlockIndex(dmdk_BlockHash::get(block_hash)));
    if (!block_index) {
        LogDebug(BCLog::KERNEL, "A block with the given hash is not indexed.");
        return nullptr;
    }
    return dmdk_BlockTreeEntry::ref(block_index);
}

const dmdk_BlockTreeEntry* dmdk_chainstate_manager_get_best_entry(const dmdk_ChainstateManager* chainstate_manager)
{
    auto& chainman = *dmdk_ChainstateManager::get(chainstate_manager).m_chainman;
    return dmdk_BlockTreeEntry::ref(WITH_LOCK(chainman.GetMutex(), return chainman.m_best_header));
}

void dmdk_chainstate_manager_destroy(dmdk_ChainstateManager* chainman)
{
    {
        LOCK(dmdk_ChainstateManager::get(chainman).m_chainman->GetMutex());
        for (const auto& chainstate : dmdk_ChainstateManager::get(chainman).m_chainman->m_chainstates) {
            if (chainstate->CanFlushToDisk()) {
                chainstate->ForceFlushStateToDisk();
                chainstate->ResetCoinsViews();
            }
        }
    }

    delete chainman;
}

int dmdk_chainstate_manager_import_blocks(dmdk_ChainstateManager* chainman, const char** block_file_paths_data, size_t* block_file_paths_lens, size_t block_file_paths_data_len)
{
    try {
        std::vector<fs::path> import_files;
        import_files.reserve(block_file_paths_data_len);
        for (uint32_t i = 0; i < block_file_paths_data_len; i++) {
            if (block_file_paths_data[i] != nullptr) {
                import_files.emplace_back(std::string{block_file_paths_data[i], block_file_paths_lens[i]}.c_str());
            }
        }
        auto& chainman_ref{*dmdk_ChainstateManager::get(chainman).m_chainman};
        node::ImportBlocks(chainman_ref, import_files);
        WITH_LOCK(::cs_main, chainman_ref.UpdateIBDStatus());
    } catch (const std::exception& e) {
        LogError("Failed to import blocks: %s", e.what());
        return -1;
    }
    return 0;
}

dmdk_Block* dmdk_block_create(const void* raw_block, size_t raw_block_length)
{
    assert(raw_block != nullptr || raw_block_length == 0);
    auto block{std::make_shared<CBlock>()};

    SpanReader stream{std::span{reinterpret_cast<const std::byte*>(raw_block), raw_block_length}};

    try {
        stream >> TX_WITH_WITNESS(*block);
    } catch (...) {
        LogDebug(BCLog::KERNEL, "Block decode failed.");
        return nullptr;
    }

    return dmdk_Block::create(block);
}

dmdk_Block* dmdk_block_copy(const dmdk_Block* block)
{
    return dmdk_Block::copy(block);
}

int dmdk_block_check(const dmdk_Block* block, const dmdk_ConsensusParams* consensus_params, dmdk_BlockCheckFlags flags, dmdk_BlockValidationState* validation_state)
{
    auto& state = dmdk_BlockValidationState::get(validation_state);
    state = BlockValidationState{};

    const bool check_pow    = (flags & dmdk_BlockCheckFlags_POW) != 0;
    const bool check_merkle = (flags & dmdk_BlockCheckFlags_MERKLE) != 0;

    const bool result = CheckBlock(*dmdk_Block::get(block), state, dmdk_ConsensusParams::get(consensus_params), /*fCheckPOW=*/check_pow, /*fCheckMerkleRoot=*/check_merkle);

    return result ? 1 : 0;
}

size_t dmdk_block_count_transactions(const dmdk_Block* block)
{
    return dmdk_Block::get(block)->vtx.size();
}

const dmdk_Transaction* dmdk_block_get_transaction_at(const dmdk_Block* block, size_t index)
{
    assert(index < dmdk_Block::get(block)->vtx.size());
    return dmdk_Transaction::ref(&dmdk_Block::get(block)->vtx[index]);
}

dmdk_BlockHeader* dmdk_block_get_header(const dmdk_Block* block)
{
    const auto& block_ptr = dmdk_Block::get(block);
    return dmdk_BlockHeader::create(static_cast<const CBlockHeader&>(*block_ptr));
}

int dmdk_block_to_bytes(const dmdk_Block* block, dmdk_WriteBytes writer, void* user_data)
{
    try {
        WriterStream ws{writer, user_data};
        ws << TX_WITH_WITNESS(*dmdk_Block::get(block));
        return 0;
    } catch (...) {
        return -1;
    }
}

dmdk_BlockHash* dmdk_block_get_hash(const dmdk_Block* block)
{
    return dmdk_BlockHash::create(dmdk_Block::get(block)->GetHash());
}

void dmdk_block_destroy(dmdk_Block* block)
{
    delete block;
}

dmdk_Block* dmdk_block_read(const dmdk_ChainstateManager* chainman, const dmdk_BlockTreeEntry* entry)
{
    auto block{std::make_shared<CBlock>()};
    if (!dmdk_ChainstateManager::get(chainman).m_chainman->m_blockman.ReadBlock(*block, dmdk_BlockTreeEntry::get(entry))) {
        LogError("Failed to read block.");
        return nullptr;
    }
    return dmdk_Block::create(block);
}

dmdk_BlockHeader* dmdk_block_tree_entry_get_block_header(const dmdk_BlockTreeEntry* entry)
{
    return dmdk_BlockHeader::create(dmdk_BlockTreeEntry::get(entry).GetBlockHeader());
}

int32_t dmdk_block_tree_entry_get_height(const dmdk_BlockTreeEntry* entry)
{
    return dmdk_BlockTreeEntry::get(entry).nHeight;
}

const dmdk_BlockHash* dmdk_block_tree_entry_get_block_hash(const dmdk_BlockTreeEntry* entry)
{
    return dmdk_BlockHash::ref(dmdk_BlockTreeEntry::get(entry).phashBlock);
}

int dmdk_block_tree_entry_equals(const dmdk_BlockTreeEntry* entry1, const dmdk_BlockTreeEntry* entry2)
{
    return &dmdk_BlockTreeEntry::get(entry1) == &dmdk_BlockTreeEntry::get(entry2);
}

dmdk_BlockHash* dmdk_block_hash_create(const unsigned char block_hash[32])
{
    return dmdk_BlockHash::create(std::span<const unsigned char>{block_hash, 32});
}

dmdk_BlockHash* dmdk_block_hash_copy(const dmdk_BlockHash* block_hash)
{
    return dmdk_BlockHash::copy(block_hash);
}

void dmdk_block_hash_to_bytes(const dmdk_BlockHash* block_hash, unsigned char output[32])
{
    std::memcpy(output, dmdk_BlockHash::get(block_hash).begin(), 32);
}

int dmdk_block_hash_equals(const dmdk_BlockHash* hash1, const dmdk_BlockHash* hash2)
{
    return dmdk_BlockHash::get(hash1) == dmdk_BlockHash::get(hash2);
}

void dmdk_block_hash_destroy(dmdk_BlockHash* hash)
{
    delete hash;
}

dmdk_BlockSpentOutputs* dmdk_block_spent_outputs_read(const dmdk_ChainstateManager* chainman, const dmdk_BlockTreeEntry* entry)
{
    auto block_undo{std::make_shared<CBlockUndo>()};
    if (dmdk_BlockTreeEntry::get(entry).nHeight < 1) {
        LogDebug(BCLog::KERNEL, "The genesis block does not have any spent outputs.");
        return dmdk_BlockSpentOutputs::create(block_undo);
    }
    if (!dmdk_ChainstateManager::get(chainman).m_chainman->m_blockman.ReadBlockUndo(*block_undo, dmdk_BlockTreeEntry::get(entry))) {
        LogError("Failed to read block spent outputs data.");
        return nullptr;
    }
    return dmdk_BlockSpentOutputs::create(block_undo);
}

dmdk_BlockSpentOutputs* dmdk_block_spent_outputs_copy(const dmdk_BlockSpentOutputs* block_spent_outputs)
{
    return dmdk_BlockSpentOutputs::copy(block_spent_outputs);
}

size_t dmdk_block_spent_outputs_count(const dmdk_BlockSpentOutputs* block_spent_outputs)
{
    return dmdk_BlockSpentOutputs::get(block_spent_outputs)->vtxundo.size();
}

const dmdk_TransactionSpentOutputs* dmdk_block_spent_outputs_get_transaction_spent_outputs_at(const dmdk_BlockSpentOutputs* block_spent_outputs, size_t transaction_index)
{
    assert(transaction_index < dmdk_BlockSpentOutputs::get(block_spent_outputs)->vtxundo.size());
    const auto* tx_undo{&dmdk_BlockSpentOutputs::get(block_spent_outputs)->vtxundo.at(transaction_index)};
    return dmdk_TransactionSpentOutputs::ref(tx_undo);
}

void dmdk_block_spent_outputs_destroy(dmdk_BlockSpentOutputs* block_spent_outputs)
{
    delete block_spent_outputs;
}

dmdk_TransactionSpentOutputs* dmdk_transaction_spent_outputs_copy(const dmdk_TransactionSpentOutputs* transaction_spent_outputs)
{
    return dmdk_TransactionSpentOutputs::copy(transaction_spent_outputs);
}

size_t dmdk_transaction_spent_outputs_count(const dmdk_TransactionSpentOutputs* transaction_spent_outputs)
{
    return dmdk_TransactionSpentOutputs::get(transaction_spent_outputs).vprevout.size();
}

void dmdk_transaction_spent_outputs_destroy(dmdk_TransactionSpentOutputs* transaction_spent_outputs)
{
    delete transaction_spent_outputs;
}

const dmdk_Coin* dmdk_transaction_spent_outputs_get_coin_at(const dmdk_TransactionSpentOutputs* transaction_spent_outputs, size_t coin_index)
{
    assert(coin_index < dmdk_TransactionSpentOutputs::get(transaction_spent_outputs).vprevout.size());
    const Coin* coin{&dmdk_TransactionSpentOutputs::get(transaction_spent_outputs).vprevout.at(coin_index)};
    return dmdk_Coin::ref(coin);
}

dmdk_Coin* dmdk_coin_copy(const dmdk_Coin* coin)
{
    return dmdk_Coin::copy(coin);
}

uint32_t dmdk_coin_confirmation_height(const dmdk_Coin* coin)
{
    return dmdk_Coin::get(coin).nHeight;
}

int dmdk_coin_is_coinbase(const dmdk_Coin* coin)
{
    return dmdk_Coin::get(coin).IsCoinBase() ? 1 : 0;
}

const dmdk_TransactionOutput* dmdk_coin_get_output(const dmdk_Coin* coin)
{
    return dmdk_TransactionOutput::ref(&dmdk_Coin::get(coin).out);
}

void dmdk_coin_destroy(dmdk_Coin* coin)
{
    delete coin;
}

int dmdk_chainstate_manager_process_block(
    dmdk_ChainstateManager* chainman,
    const dmdk_Block* block,
    int* _new_block)
{
    bool new_block;
    auto result = dmdk_ChainstateManager::get(chainman).m_chainman->ProcessNewBlock(dmdk_Block::get(block), /*force_processing=*/true, /*min_pow_checked=*/true, /*new_block=*/&new_block);
    if (_new_block) {
        *_new_block = new_block ? 1 : 0;
    }
    return result ? 0 : -1;
}

dmdk_BlockValidationState* dmdk_chainstate_manager_process_block_header(
    dmdk_ChainstateManager* chainstate_manager,
    const dmdk_BlockHeader* header)
{
    try {
        auto& chainman = dmdk_ChainstateManager::get(chainstate_manager).m_chainman;

        auto state = dmdk_BlockValidationState::create();
        bool result{chainman->ProcessNewBlockHeaders({&dmdk_BlockHeader::get(header), 1}, /*min_pow_checked=*/true, dmdk_BlockValidationState::get(state))};
        assert(result == dmdk_BlockValidationState::get(state).IsValid());
        return state;
    } catch (const std::exception& e) {
        LogError("Failed to process block header: %s", e.what());
        return nullptr;
    }
}

const dmdk_Chain* dmdk_chainstate_manager_get_active_chain(const dmdk_ChainstateManager* chainman)
{
    return dmdk_Chain::ref(&WITH_LOCK(dmdk_ChainstateManager::get(chainman).m_chainman->GetMutex(), return dmdk_ChainstateManager::get(chainman).m_chainman->ActiveChain()));
}

int32_t dmdk_chain_get_height(const dmdk_Chain* chain)
{
    LOCK(::cs_main);
    return dmdk_Chain::get(chain).Height();
}

const dmdk_BlockTreeEntry* dmdk_chain_get_by_height(const dmdk_Chain* chain, int32_t height)
{
    LOCK(::cs_main);
    return dmdk_BlockTreeEntry::ref(dmdk_Chain::get(chain)[height]);
}

int dmdk_chain_contains(const dmdk_Chain* chain, const dmdk_BlockTreeEntry* entry)
{
    LOCK(::cs_main);
    return dmdk_Chain::get(chain).Contains(dmdk_BlockTreeEntry::get(entry)) ? 1 : 0;
}

dmdk_BlockHeader* dmdk_block_header_create(const void* raw_block_header, size_t raw_block_header_len)
{
    assert(raw_block_header != nullptr && raw_block_header_len == 80);
    auto header{std::make_unique<CBlockHeader>()};
    SpanReader stream{std::span{reinterpret_cast<const std::byte*>(raw_block_header), raw_block_header_len}};

    try {
        stream >> *header;
    } catch (...) {
        LogError("Block header decode failed.");
        return nullptr;
    }

    return dmdk_BlockHeader::ref(header.release());
}

dmdk_BlockHeader* dmdk_block_header_copy(const dmdk_BlockHeader* header)
{
    return dmdk_BlockHeader::copy(header);
}

dmdk_BlockHash* dmdk_block_header_get_hash(const dmdk_BlockHeader* header)
{
    return dmdk_BlockHash::create(dmdk_BlockHeader::get(header).GetHash());
}

const dmdk_BlockHash* dmdk_block_header_get_prev_hash(const dmdk_BlockHeader* header)
{
    return dmdk_BlockHash::ref(&dmdk_BlockHeader::get(header).hashPrevBlock);
}

uint32_t dmdk_block_header_get_timestamp(const dmdk_BlockHeader* header)
{
    return dmdk_BlockHeader::get(header).nTime;
}

uint32_t dmdk_block_header_get_bits(const dmdk_BlockHeader* header)
{
    return dmdk_BlockHeader::get(header).nBits;
}

int32_t dmdk_block_header_get_version(const dmdk_BlockHeader* header)
{
    return dmdk_BlockHeader::get(header).nVersion;
}

uint32_t dmdk_block_header_get_nonce(const dmdk_BlockHeader* header)
{
    return dmdk_BlockHeader::get(header).nNonce;
}

int dmdk_block_header_to_bytes(const dmdk_BlockHeader* header, unsigned char output[80])
{
    try {
        SpanWriter{std::as_writable_bytes(std::span{output, 80})} << dmdk_BlockHeader::get(header);
        return 0;
    } catch (...) {
        return -1;
    }
}

void dmdk_block_header_destroy(dmdk_BlockHeader* header)
{
    delete header;
}

dmdk_ValidationMode dmdk_tx_validation_state_get_validation_mode(const dmdk_TxValidationState* state_)
{
    const auto& state = dmdk_TxValidationState::get(state_);
    if (state.IsValid()) return dmdk_ValidationMode_VALID;
    if (state.IsInvalid()) return dmdk_ValidationMode_INVALID;
    return dmdk_ValidationMode_INTERNAL_ERROR;
}

dmdk_TxValidationState* dmdk_tx_validation_state_create()
{
    return dmdk_TxValidationState::create();
}

dmdk_TxValidationResult dmdk_tx_validation_state_get_tx_validation_result(const dmdk_TxValidationState* state_)
{
    switch (dmdk_TxValidationState::get(state_).GetResult()) {
    case TxValidationResult::TX_RESULT_UNSET:        return dmdk_TxValidationResult_UNSET;
    case TxValidationResult::TX_CONSENSUS:           return dmdk_TxValidationResult_CONSENSUS;
    case TxValidationResult::TX_INPUTS_NOT_STANDARD: return dmdk_TxValidationResult_INPUTS_NOT_STANDARD;
    case TxValidationResult::TX_NOT_STANDARD:        return dmdk_TxValidationResult_NOT_STANDARD;
    case TxValidationResult::TX_MISSING_INPUTS:      return dmdk_TxValidationResult_MISSING_INPUTS;
    case TxValidationResult::TX_PREMATURE_SPEND:     return dmdk_TxValidationResult_PREMATURE_SPEND;
    case TxValidationResult::TX_WITNESS_MUTATED:     return dmdk_TxValidationResult_WITNESS_MUTATED;
    case TxValidationResult::TX_WITNESS_STRIPPED:    return dmdk_TxValidationResult_WITNESS_STRIPPED;
    case TxValidationResult::TX_CONFLICT:            return dmdk_TxValidationResult_CONFLICT;
    case TxValidationResult::TX_MEMPOOL_POLICY:      return dmdk_TxValidationResult_MEMPOOL_POLICY;
    case TxValidationResult::TX_NO_MEMPOOL:          return dmdk_TxValidationResult_NO_MEMPOOL;
    case TxValidationResult::TX_RECONSIDERABLE:      return dmdk_TxValidationResult_RECONSIDERABLE;
    case TxValidationResult::TX_UNKNOWN:             return dmdk_TxValidationResult_UNKNOWN;
    } // no default case, so the compiler can warn about missing cases
    assert(false);
}

void dmdk_tx_validation_state_destroy(dmdk_TxValidationState* state)
{
    delete state;
}

int dmdk_transaction_check(const dmdk_Transaction* tx, dmdk_TxValidationState* validation_state)
{
    auto& state = dmdk_TxValidationState::get(validation_state);
    state = TxValidationState{};
    const bool ok = CheckTransaction(*dmdk_Transaction::get(tx), state);
    return ok ? 1 : 0;
}

int dmdk_set_mock_time(int64_t timestamp)
{
    constexpr int64_t max_time{std::numeric_limits<uint32_t>::max()};
    if (timestamp < 0 || timestamp > max_time) {
        return -1;
    }
    SetMockTime(std::chrono::seconds{timestamp});
    return 0;
}
