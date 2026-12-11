/*
 * Wallet2 C ABI calls that monero_c does not have, built into libmonero_wallet2_api_c beside
 * monero_c's own. Logos code, kept apart from monero_c's shim so that stays verbatim, and
 * prefixed LOGOS_ so no future monero_c symbol can collide with it.
 */
#ifndef LOGOS_WALLET2_EXT_H
#define LOGOS_WALLET2_EXT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

#ifdef __MINGW32__
    #define LOGOS_ADDAPI __declspec(dllexport)
#else
    #define LOGOS_ADDAPI __attribute__((__visibility__("default")))
#endif

/*
 * The key image of each output the wallet received, in transfer order, each with its signature
 * by the output's secret key (64 bytes, c then r): wallet2's export_key_images, as wallet RPC
 * export_key_images returns it, unencrypted.
 *
 * Entries are "<key image hex>:<signature hex>", joined by `separator`. `all` exports every
 * output; otherwise from the first whose key image was requested. `offset`, if not NULL, gets the
 * transfer index of the first entry.
 *
 * Returns NULL on failure, with the wallet's status set (MONERO_Wallet_status,
 * MONERO_Wallet_errorString): a view-only wallet, a background sync, a key image that does not
 * match. Otherwise a string the caller owns, even when empty: release it with MONERO_free.
 *
 * The signatures prove ownership of the outputs to whoever holds them, and the key images show
 * when each output is spent: only the wallet's owner should hand them out.
 */
extern LOGOS_ADDAPI const char* LOGOS_Wallet_exportSignedKeyImages(void* wallet_ptr, bool all, const char* separator, uint64_t* offset);

#ifdef __cplusplus
}
#endif

#endif
