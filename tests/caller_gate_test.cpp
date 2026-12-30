// Who may build, send and delete: caller_gate.h against the caller documents the host pushes.
// No wallet, no monero_c: it is a function of the caller alone.
#include <cstdio>
#include <string>

#include "../src/caller_gate.h"

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

// The caller as a handler sees it during one dispatch.
static bool admitted(const char* callerJson, bool hostAllowed) {
    logos::detail::setCallCaller(callerJson);
    const bool ok = caller_gate::admits(logos::currentCaller(), hostAllowed);
    logos::detail::setCallCaller(nullptr);
    return ok;
}

int main() {
    const char* backend  = R"({"kind":"module","name":"phi_monero_wallet_backend"})";
    const char* instance = R"({"kind":"module","name":"phi_monero_wallet_backend","instance":"b"})";

    CHECK(admitted(backend, false));
    CHECK(admitted(instance, false));
    CHECK(admitted(backend, true));

    // Any other installed module, whatever its name resembles.
    CHECK(!admitted(R"({"kind":"module","name":"zxmr_module"})", false));
    CHECK(!admitted(R"({"kind":"module","name":"phi_monero_wallet_ui_backend"})", false));
    CHECK(!admitted(R"({"kind":"module","name":"phi_monero_wallet_ui"})", false));
    CHECK(!admitted(R"({"kind":"module","name":"monero_wallet_backend_2"})", false));
    CHECK(!admitted(R"({"kind":"module","name":"Monero_Wallet_Backend"})", false));
    CHECK(!admitted(R"({"kind":"module","name":"zxmr_module"})", true));

    // A caller derived from the backend is not the backend; nor an operator of that name.
    CHECK(!admitted(R"({"kind":"derived","parent":"phi_monero_wallet_backend","leaf":"x"})", false));
    CHECK(!admitted(R"({"kind":"derived","parent":"phi_monero_wallet_backend","leaf":"x"})", true));
    CHECK(!admitted(R"({"kind":"operator","name":"phi_monero_wallet_backend"})", true));

    // Unreadable, empty, or from a newer protocol: fail closed.
    CHECK(!admitted(R"({"kind":"unknown"})", false));
    CHECK(!admitted(R"({"kind":"unknown"})", true));
    CHECK(!admitted("not json", true));
    CHECK(!admitted(R"({"kind":"module"})", true));
    CHECK(!admitted(R"({"kind":"module","name":""})", true));
    CHECK(!admitted(R"({"kind":"future","name":"phi_monero_wallet_backend"})", true));

    // No dispatch in flight (a worker thread, a timer): Unknown.
    CHECK(!caller_gate::admits(logos::currentCaller(), true));

    // The host only on the operator's opt-in.
    CHECK(!admitted(R"({"kind":"host"})", false));
    CHECK(admitted(R"({"kind":"host"})", true));
    // A name in the host's document grants nothing.
    CHECK(!admitted(R"({"kind":"host","name":"phi_monero_wallet_backend"})", false));

    // The ticket kinds that spend, and only those.
    CHECK(caller_gate::spendKind("create_transaction"));
    CHECK(caller_gate::spendKind("commit_transaction"));
    CHECK(caller_gate::spendKind("dispose_transaction"));
    CHECK(!caller_gate::spendKind("open_wallet"));
    CHECK(!caller_gate::spendKind("close_wallet"));
    CHECK(!caller_gate::spendKind("create_transaction "));
    CHECK(!caller_gate::spendKind(""));

    CHECK(caller_gate::refusal().find("not authorized") == 0);

    if (failures) { std::printf("%d failed\n", failures); return 1; }
    std::printf("caller_gate: all passed\n");
    return 0;
}
