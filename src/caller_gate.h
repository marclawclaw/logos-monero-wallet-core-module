#pragma once

#include <string>

#include <logos_caller.h>

/// Who may build, relay or drop a transaction, or delete a wallet's files: the calls that move
/// or destroy money. A pure function of the caller the host reports, so it is tested without a
/// wallet (tests/caller_gate_test.cpp).
///
/// Before this, any installed module could call `startJob("create_transaction")` and then
/// `startJob("commit_transaction")` on whatever wallet was open, no password, past the approver
/// that phi_monero_wallet_backend puts in front of a send. Now only phi_monero_wallet_backend may: it is
/// the one caller that needs them, and it holds the approval step.
///
/// The host (the logoscore command line, what the doctests and tools/ drive this module with) is
/// refused unless the module's process was started with MONERO_WALLET_CORE_ALLOW_HOST=1. That
/// stays off in a real install: the host's identity is also what any other app's view presents,
/// so allowing it would allow them.
namespace caller_gate {

/// The one module the transaction and delete calls answer.
inline const char* backendName() { return "phi_monero_wallet_backend"; }

/// The ticket kinds that build, relay or drop a transaction.
inline bool spendKind(const std::string& kind) {
    return kind == "create_transaction" || kind == "commit_transaction" || kind == "dispose_transaction";
}

/// Whether `caller` may make a spend or delete call. `hostAllowed` is the operator's opt-in for
/// the command line.
inline bool admits(const logos::LogosCaller& caller, bool hostAllowed) {
    if (caller.isModule(backendName())) return true;
    return hostAllowed && caller.isHost();
}

/// The refusal, for a reply.
inline std::string refusal() {
    return std::string("not authorized: only ") + backendName() + " may build, send or delete";
}

}  // namespace caller_gate
