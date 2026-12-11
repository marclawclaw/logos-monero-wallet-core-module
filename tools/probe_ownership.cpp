// Which monero_c const char* returns are heap-allocated (must be freed) and which are not?
// Each candidate runs in a forked child, so an invalid free aborts only that child.
#include "monero_wallet2_api_c.h"
#include "logos_wallet2_ext.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

static void* g_wm = nullptr;
static void* g_w  = nullptr;

// Returns true if freeing the pointer survived.
static bool probe(const char* name, const char* (*get)()) {
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        const char* p = get();
        std::string copy = p ? p : "(null)";
        if (p) MONERO_free(const_cast<char*>(p));   // the thing under test
        _exit(0);
    }
    int st = 0; waitpid(pid, &st, 0);
    bool ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
    printf("  %-46s free() -> %s\n", name, ok ? "SAFE" : (WIFSIGNALED(st) ? "ABORTED (must NOT be freed)" : "exit!=0"));
    return ok;
}

static void* g_pt = nullptr;
static void* g_coin = nullptr;
static std::string g_txid;

int main(int argc, char** argv) {
    const char* dir = argv[1]; const char* name = argv[2]; const char* pw = argv[3]; const char* node = argv[4];
    // Optional: the network type (0 mainnet and regtest, 1 testnet, 2 stagenet), and the id of a
    // transaction the wallet sent, for getTxKey.
    const int nettype = argc > 5 ? atoi(argv[5]) : 2;
    if (argc > 6) g_txid = argv[6];
    g_wm = MONERO_WalletManagerFactory_getWalletManager();
    std::string path = std::string(dir) + "/" + name;
    g_w = MONERO_WalletManager_openWallet(g_wm, path.c_str(), pw, nettype);
    if (!g_w) { printf("open failed\n"); return 1; }
    MONERO_Wallet_init(g_w, node, 0, "", "", false, false, "");
    printf("wallet open: status=%d\n", MONERO_Wallet_status(g_w));

    printf("\n-- control: functions we free everywhere and that have never crashed --\n");
    probe("MONERO_Wallet_address(0,0)", []{ return MONERO_Wallet_address(g_w, 0, 0); });
    probe("MONERO_Wallet_getSubaddressLabel(0,0)", []{ return MONERO_Wallet_getSubaddressLabel(g_w, 0, 0); });

    // A doomed transaction still yields a PendingTransaction object with a status/errorString.
    g_pt = MONERO_Wallet_createTransaction(g_w, MONERO_Wallet_address(g_w, 0, 0), "",
                                           1000000000000000ULL /* absurd */, 0, 0, 0, "", ",");
    printf("\npendingTx=%p status=%d\n", g_pt, g_pt ? MONERO_PendingTransaction_status(g_pt) : -1);
    if (g_pt) {
        printf("\n-- the two calls doCommit makes --\n");
        probe("MONERO_PendingTransaction_errorString", []{ return MONERO_PendingTransaction_errorString(g_pt); });
        probe("MONERO_PendingTransaction_txid(\",\")",  []{ return MONERO_PendingTransaction_txid(g_pt, ","); });
    }

    printf("\n-- revealTxKey, signMessage, exportSignedKeyImages, receivedOutputs --\n");
    if (!g_txid.empty())
        probe("MONERO_Wallet_getTxKey", []{ return MONERO_Wallet_getTxKey(g_w, g_txid.c_str()); });
    probe("MONERO_Wallet_getTxKey(unknown txid)", []{ return MONERO_Wallet_getTxKey(g_w, std::string(64, '0').c_str()); });
    probe("MONERO_Wallet_errorString", []{ return MONERO_Wallet_errorString(g_w); });
    probe("MONERO_Wallet_signMessage", []{ return MONERO_Wallet_signMessage(g_w, "zXMR", ""); });
    probe("LOGOS_Wallet_exportSignedKeyImages(all)", []{ return LOGOS_Wallet_exportSignedKeyImages(g_w, true, ",", nullptr); });
    probe("LOGOS_Wallet_exportSignedKeyImages(new)", []{ return LOGOS_Wallet_exportSignedKeyImages(g_w, false, ",", nullptr); });
    void* coins = MONERO_Wallet_coins(g_w);
    MONERO_Coins_refresh(coins);
    g_coin = MONERO_Coins_count(coins) > 0 ? MONERO_Coins_coin(coins, 0) : nullptr;
    printf("coins=%d\n", MONERO_Coins_count(coins));
    if (g_coin) {
        probe("MONERO_CoinsInfo_hash", []{ return MONERO_CoinsInfo_hash(g_coin); });
        probe("MONERO_CoinsInfo_pubKey", []{ return MONERO_CoinsInfo_pubKey(g_coin); });
        probe("MONERO_CoinsInfo_keyImage", []{ return MONERO_CoinsInfo_keyImage(g_coin); });
    }
    return 0;
}
