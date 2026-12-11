// The engine's side of proofs.py: opens a wallet monero-wallet-rpc made, on a regtest node, and
// prints what revealTxKey, exportSignedKeyImages, receivedOutputs and signMessage return, as one
// JSON object.
// Usage: driver WALLETS_DIR NAME PASSWORD NODE_URL MESSAGE FOREIGN_ADDRESS TXID...
#include <chrono>
#include <cstdio>
#include <iostream>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

#include "wallet_runtime.h"

extern "C" {
#include "monero_wallet2_api_c.h"
}

using json = nlohmann::json;
using namespace std::chrono_literals;

namespace {

json job(WalletRuntime& rt, const std::string& kind, const json& params) {
    const json s = rt.startJob(kind, params);
    if (!s.value("ok", false)) return s;
    const std::string id = s["jobId"], rc = s["receipt"];
    for (int i = 0; i < 1200; ++i) {
        const std::string st = rt.jobStatus(id, rc).value("state", "");
        if (st == "done" || st == "failed") break;
        std::this_thread::sleep_for(100ms);
    }
    json r = rt.jobResult(id, rc);
    rt.ackJob(id, rc);
    return r;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 7) {
        std::fprintf(stderr, "usage: driver WALLETS_DIR NAME PASSWORD NODE_URL MESSAGE FOREIGN_ADDRESS TXID...\n");
        return 2;
    }
    const std::string dir = argv[1], name = argv[2], password = argv[3], url = argv[4];
    const std::string message = argv[5], foreign = argv[6];
    const int txids = 7;
    const json node{{"url", url}, {"trusted", true}, {"torUse", "none"}, {"route", "direct"}};
    WalletRuntime rt([](const std::string&, const json&) {}, [&](const std::string&) { return node; });
    rt.setWalletsDir(dir);
    MONERO_WalletManagerFactory_setLogCategories("*:FATAL");   // wallet2 logs to stdout, which is ours

    json out;
    out["open"] = job(rt, "open_wallet", {{"name", name}, {"password", password}, {"network", "regtest"}});
    if (!out["open"].value("ok", false)) { std::cout << out.dump() << std::endl; return 1; }
    for (int i = 0; i < 600 && !rt.status().value("synchronized", false); ++i) std::this_thread::sleep_for(100ms);
    out["synchronized"] = rt.status().value("synchronized", false);

    out["txKeys"] = json::object();
    for (int i = txids; i < argc; ++i) out["txKeys"][argv[i]] = rt.revealTxKey(password, argv[i]);
    out["signed"] = rt.exportSignedKeyImages(password, true);
    out["signedNew"] = rt.exportSignedKeyImages(password, false);
    out["outputs"] = rt.receivedOutputs();
    const json subs = rt.subaddresses(0);
    const std::string sub = subs.size() > 1 ? subs[1].value("address", "") : "";
    out["signed_messages"] = {
        {"primary", rt.signMessage(password, message, "")},
        {"subaddress", rt.signMessage(password, message, sub)},
    };

    // The discipline: a wrong password, a malformed txid and one this wallet did not send.
    out["refused"] = {
        {"txKeyWrongPassword", rt.revealTxKey(password + "x", argc > txids ? argv[txids] : std::string(64, '0'))},
        {"signWrongPassword", rt.signMessage(password + "x", message, "")},
        {"signForeignAddress", rt.signMessage(password, message, foreign)},
        {"signedWrongPassword", rt.exportSignedKeyImages(password + "x", true)},
        {"txKeyMalformed", rt.revealTxKey(password, "nothex")},
        {"txKeyUnknown", rt.revealTxKey(password, std::string(64, '0'))},
    };

    job(rt, "close_wallet", json::object());
    out["closed"] = rt.receivedOutputs();
    rt.shutdown();
    std::cout << out.dump() << std::endl;
    return 0;
}
