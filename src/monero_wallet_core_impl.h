#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include <logos_json.h>
#include <logos_module_context.h>
#include <logos_result.h>

class WalletRuntime;

/// In-process Monero wallet engine.
///
/// Wraps monero_c — the C ABI form of Monero's own `wallet2_api.h` — so the wallet family
/// inherits the reference wallet's semantics (seed, wallet file, subaddresses, sync,
/// transaction construction) with no subprocess and no bundled executable. The library is
/// LGPL-3.0 and is linked DYNAMICALLY as a separate shared object beside this plugin.
///
/// This is the ONLY module in which a wallet password or key exists. The password reaches
/// `openWallet` and is never persisted or cached; the seed leaves only as the explicit
/// return of revealSeed(), which re-checks the password first.
///
/// Every long wallet2 call (open, create, restore, close, createTransaction, commit) blocks
/// — an init against a remote node is ~2.6 s and a first scan is minutes — so they are
/// TICKETS served by a worker thread: startJob() → jobStatus() → jobResult() → ackJob().
/// Reads (balance, address, heights, history) answer directly.
///
/// `concurrency: "multi"`: methods may be dispatched concurrently; state is guarded inside.
class MoneroWalletCoreImpl : public LogosModuleContext {
public:
    MoneroWalletCoreImpl();
    ~MoneroWalletCoreImpl();

    // ── Tickets ──────────────────────────────────────────────────────────

    /// Queue a long operation. `kind` is one of: open_wallet, create_wallet,
    /// restore_from_seed, restore_from_keys, close_wallet, rescan, create_transaction,
    /// commit_transaction, dispose_transaction, change_password.
    ///
    /// `params` per kind (all strings unless noted):
    ///   open_wallet        { name, password, network }
    ///   create_wallet      { name, password, network, language? }
    ///   restore_from_seed  { name, password, network, seed, restoreHeight(number), seedOffset? }
    ///   restore_from_keys  { name, password, network, address, viewKey, spendKey?, restoreHeight(number) }
    ///   close_wallet       { }
    ///   rescan             { }
    ///   create_transaction { address, amount (decimal atomic units), priority(number 0-3)?, accountIndex(number)?, paymentId?,
    ///                        wallet? (refused unless it names the open wallet) }
    ///   commit_transaction { txHandle }
    ///   dispose_transaction{ txHandle }
    ///   change_password    { oldPassword, newPassword }
    ///
    /// Returns `{ jobId, receipt }`. The receipt is required by every follow-up call so a
    /// job id alone (which crosses the event plane) authorises nothing.
    ///
    /// create_transaction, commit_transaction and dispose_transaction answer phi_monero_wallet_backend
    /// only (logos::currentCaller()), as the `...Unlocked` calls below do: any other caller is
    /// refused `not authorized`, so no other module can build or relay a transaction past the
    /// backend's approver. The host is refused too unless the process was started with
    /// MONERO_WALLET_CORE_ALLOW_HOST=1 (the doctests and tools/). See caller_gate.h.
    StdLogosResult startJob(const std::string& kind, const LogosMap& params);

    /// `{ ok, state: "queued"|"running"|"done"|"failed", progress, error }`.
    LogosMap jobStatus(const std::string& jobId, const std::string& receipt);

    /// The job's result, once. Fails while the job is not done, and after it was acked.
    StdLogosResult jobResult(const std::string& jobId, const std::string& receipt);

    /// Forget a finished job. Returns false for an unknown id or a wrong receipt.
    bool ackJob(const std::string& jobId, const std::string& receipt);

    /// Cancel a queued job. A running wallet2 call cannot be interrupted; returns false then.
    bool cancelJob(const std::string& jobId, const std::string& receipt);

    // ── Reads — answer directly ──────────────────────────────────────────

    /// @code{.json}
    /// { "state": "no_wallet|opening|syncing|ready|closing|failed",
    ///   "wallet": string, "network": string, "address": string,
    ///   "connected": bool, "synchronized": bool,
    ///   "walletHeight": number, "daemonHeight": number,
    ///   "watchOnly": bool, "lastError": string, "libraryVersion": string }
    /// @endcode
    LogosMap status();

    /// Balances in ATOMIC UNITS as decimal strings (1 XMR = 1e12; a JSON number loses
    /// precision above 2^53).
    std::string balance(int64_t accountIndex);
    std::string unlockedBalance(int64_t accountIndex);

    /// The address at (account, index). (0, 0) is the primary address.
    std::string address(int64_t accountIndex, int64_t addressIndex);

    /// `[ { index, address } ]` for one account.
    LogosList subaddresses(int64_t accountIndex);

    /// Add a subaddress to an account. Returns `{ index, address }`.
    StdLogosResult createSubaddress(int64_t accountIndex, const std::string& label);
    /// Rename (or clear, with an empty string) a subaddress label. Returns `{ index, label }`.
    StdLogosResult setSubaddressLabel(int64_t accountIndex, int64_t addressIndex, const std::string& label);

    /// `[ { txid, direction: "in"|"out", amount, fee, height, confirmations, timestamp,
    ///      pending, failed, unlockTime, paymentId } ]`, amounts as decimal strings.
    LogosList history();

    /// Whether `addr` is valid for `network` (mainnet|stagenet|testnet|regtest).
    bool addressValid(const std::string& addr, const std::string& network);

    /// The 25-word seed, after re-checking `password` against the open wallet's keys file.
    /// The only way key material leaves this module. Never logged.
    StdLogosResult revealSeed(const std::string& password);

    /// The secret view key, same discipline as revealSeed().
    StdLogosResult revealViewKey(const std::string& password);

    /// The secret key of a transaction this wallet sent, same discipline as revealSeed(). Returns
    /// `{ txid, txKey }`: `txKey` is the main key followed by any additional keys (one per output,
    /// when the transaction pays subaddresses), 32 bytes each, as one hex string, byte for byte
    /// the `tx_key` of wallet RPC `get_tx_key`. With it anyone can prove, or check, what the
    /// transaction paid to an address: hand it only to whom the payment is proven.
    StdLogosResult revealTxKey(const std::string& password, const std::string& txid);

    /// The key image of each output this wallet received, signed with that output's secret key,
    /// same discipline as revealSeed(): wallet RPC `export_key_images`, unencrypted. `all` exports
    /// every output, otherwise those from the first whose key image was requested. Returns
    /// `{ offset, signedKeyImages: [ { keyImage, signature } ] }`, in transfer order: entry `i` is
    /// receivedOutputs()' output `offset + i`. Hex; a signature is 64 bytes, c then r, byte for
    /// byte wallet RPC's `signature`. The key images show when each output is spent: hand them
    /// only to whom that may be known. Fails for a view-only wallet.
    StdLogosResult exportSignedKeyImages(const std::string& password, bool all);

    /// Every output this wallet received, every account, in transfer order: wallet RPC
    /// `incoming_transfers` with `transfer_type: "all"`, plus each output's index in its
    /// transaction. Returns `[ { index, txid, outputIndex, pubKey, keyImage, amount, account,
    /// subaddrIndex, spent, frozen, unlocked, blockHeight, globalIndex } ]`: `pubKey` is the
    /// output's one-time public key and `keyImage` its key image (empty while unknown), both hex;
    /// `amount` a decimal string. No key material, but the history of every coin the wallet holds.
    StdLogosResult receivedOutputs();

    /// A signature of `message` with the spend key of `address`, this wallet's (empty: the
    /// primary address), same discipline as revealSeed(): wallet RPC `sign` with
    /// `signature_type: "spend"`. Returns `{ address, signature }`, `signature` a `SigV2…` string,
    /// as `sign` returns it and `verify` checks it. It proves to anyone that the holder of
    /// `address`'s spend key signed `message`: sign only what you mean to vouch for. Fails for a
    /// view-only wallet, which has no spend key.
    StdLogosResult signMessage(const std::string& password, const std::string& message, const std::string& address);

    // ── Automation (marclawclaw fork; testnet) ───────────────────────────
    //
    // revealViewKey, revealTxKey, exportSignedKeyImages, receivedOutputs and signMessage
    // WITHOUT the password, for phi_monero_wallet_backend only: it serves them to a module the
    // wallet's custodian granted automation on that wallet (phi_monero_wallet_backend's
    // docs/automation.md). Any other caller, the host included, is refused. `wallet` must be the
    // open wallet's name, checked under the wallet lock, so they work only while the custodian
    // has that wallet open: a wallet opened for automation is HOT, its funds at risk from any
    // module the backend serves.
    //
    // The caller check is this module's first: until Logos core grants per-method capabilities
    // (LOGOS-MODULE-CAPABILITY-AUTHORITY), it rests on the caller identity the host reports.
    // Same replies as the password forms.

    StdLogosResult revealViewKeyUnlocked(const std::string& wallet);
    StdLogosResult revealTxKeyUnlocked(const std::string& wallet, const std::string& txid);
    StdLogosResult exportSignedKeyImagesUnlocked(const std::string& wallet, bool all);
    StdLogosResult receivedOutputsUnlocked(const std::string& wallet);
    StdLogosResult signMessageUnlocked(const std::string& wallet, const std::string& message, const std::string& address);

    /// Wallet names present in this instance's wallets directory.
    LogosList listWallets();
    bool walletExists(const std::string& name);

    /// Delete a wallet's files for good: `<name>`, `<name>.address.txt`, then `<name>.keys`.
    /// Answers phi_monero_wallet_backend only, like the transaction tickets (caller_gate.h).
    /// Refused while that wallet is open, opening or closing, or while any queued or running job
    /// names it. Permanent by design: the money stays on the chain, and only the recovery phrase
    /// (or the keys) reaches it again. The keys file goes last, so a failure part-way leaves the
    /// wallet listed and the deletion can be retried. Returns `{ name, removed: [file names] }`.
    StdLogosResult deleteWallet(const std::string& name);

    /// This module's version and the pinned monero_c / Monero version.
    LogosMap libraryVersion();

logos_events:
    /// Emitted on every state transition with the same shape as status().
    void walletStateChanged(const std::string& payloadJson);
    /// A ticket reached a terminal state: `state` is "done" or "failed".
    void jobFinished(const std::string& jobId, const std::string& state);

protected:
    void onContextReady() override;
    LogosShutdown aboutToUnload() override;

private:
    std::unique_ptr<WalletRuntime> m_rt;
};
