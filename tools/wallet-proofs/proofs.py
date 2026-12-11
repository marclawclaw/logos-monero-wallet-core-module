"""revealTxKey, exportSignedKeyImages, receivedOutputs and signMessage against stock monero-wallet-rpc.

On a regtest monerod: monero-wallet-rpc makes a wallet, mines to it and sends two transactions,
one to two of its subaddresses (a main key and additional keys) and one to its primary address
(a main key only). It records get_tx_key, incoming_transfers and export_key_images, and closes
the wallet. The engine (driver) then opens the same file. Checked:

* each tx key is wallet-rpc's, byte for byte;
* the received outputs are incoming_transfers', in the same order, field for field;
* the key images are export_key_images', in the same order, from the same offset; signatures are
  randomised, so each is checked instead by importing the engine's export into a view-only
  wallet-rpc wallet, which refuses a bad one (and does refuse one with a flipped bit);
* signMessage's signatures, by the primary address and a subaddress, pass wallet-rpc's verify as
  spend-key SigV2 signatures, as sign's own do, and fail for another message;
* a wrong password, a malformed txid, a txid the wallet did not send and an address not the
  wallet's are refused, and a closed wallet has no outputs.

Usage: python3 -I proofs.py WORKDIR DRIVER   (monerod and monero-wallet-rpc on PATH)
"""
import json
import os
import socket
import subprocess
import sys
import time
import urllib.request

WORK, DRIVER = sys.argv[1], sys.argv[2]
PASSWORD = "pw"
# The text a reserve wallet signs to open a zXMR vault (zxmr_core::reserve_message).
MESSAGE = "zXMR reserve of operator " + "ab" * 32 + " in market " + "cd" * 32
failures = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what, flush=True)
    if not ok:
        failures.append(what)


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    n = s.getsockname()[1]
    s.close()
    return n


def post(port, path, body):
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=json.dumps(body).encode(),
                                 headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=120) as r:
        return json.load(r)


def rpc(port, method, params=None, allow_error=False):
    r = post(port, "/json_rpc", {"jsonrpc": "2.0", "id": "0", "method": method, "params": params or {}})
    if "error" in r and not allow_error:
        raise RuntimeError(f"{method}: {r['error']}")
    return r


def wait(what, f, seconds=120):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if f():
                return
        except Exception:
            pass
        time.sleep(0.5)
    raise RuntimeError(f"timed out waiting for {what}")


children = []


def spawn(args, log):
    children.append(subprocess.Popen(args, stdout=open(log, "w"), stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL))


def wallet_rpc(node, wallets):
    port = free_port()
    os.makedirs(wallets, exist_ok=True)
    spawn(["monero-wallet-rpc", "--daemon-address", f"127.0.0.1:{node}", "--trusted-daemon",
           "--allow-mismatched-daemon-version", "--disable-rpc-login", "--non-interactive", "--log-level", "0",
           "--rpc-bind-port", str(port), "--wallet-dir", wallets, "--shared-ringdb-dir", f"{WORK}/ringdb",
           "--log-file", f"{WORK}/wallet-rpc-{port}.log"], f"{WORK}/wallet-rpc-{port}.out")
    wait("monero-wallet-rpc", lambda: rpc(port, "get_version"))
    return port


def main():
    node = free_port()
    spawn(["monerod", "--regtest", "--offline", "--fixed-difficulty", "1", "--no-zmq", "--non-interactive",
           "--log-level", "0", "--data-dir", f"{WORK}/chain", "--rpc-bind-port", str(node),
           "--p2p-bind-port", str(free_port())], f"{WORK}/monerod.log")
    wait("monerod", lambda: post(node, "/get_info", {})["status"] == "OK")
    wallets = f"{WORK}/wallets"

    # ── monero-wallet-rpc: a wallet that received and sent ──
    w = wallet_rpc(node, wallets)
    rpc(w, "create_wallet", {"filename": "a", "password": PASSWORD, "language": "English"})
    primary = rpc(w, "get_address")["result"]["address"]
    subs = [rpc(w, "create_address", {"account_index": 0})["result"]["address"] for _ in range(2)]
    mine = lambda n: rpc(node, "generateblocks", {"amount_of_blocks": n, "wallet_address": primary})
    mine(80)
    rpc(w, "refresh")
    xmr = 10 ** 12
    t1 = rpc(w, "transfer", {"destinations": [{"address": subs[0], "amount": 2 * xmr},
                                              {"address": subs[1], "amount": 3 * xmr}]})["result"]["tx_hash"]
    t2 = rpc(w, "transfer", {"destinations": [{"address": primary, "amount": 1 * xmr}]})["result"]["tx_hash"]
    mine(12)
    rpc(w, "refresh")
    rpc_keys = {t: rpc(w, "get_tx_key", {"txid": t})["result"]["tx_key"] for t in (t1, t2)}
    rpc_in = rpc(w, "incoming_transfers", {"transfer_type": "all"})["result"]["transfers"]
    rpc_ki = rpc(w, "export_key_images", {"all": True})["result"]
    address, view = primary, rpc(w, "query_key", {"key_type": "view_key"})["result"]["key"]
    rpc_sig = rpc(w, "sign", {"data": MESSAGE, "signature_type": "spend"})["result"]["signature"]
    rpc(w, "create_wallet", {"filename": "other", "password": PASSWORD, "language": "English"})
    foreign = rpc(w, "get_address")["result"]["address"]
    rpc(w, "close_wallet")
    # Two subaddresses and the change: one additional key per output, after the main key.
    check(len(rpc_keys[t1]) == 64 * 4, f"wallet-rpc: the subaddress payment has three additional keys ({len(rpc_keys[t1]) // 64} keys)")
    check(len(rpc_keys[t2]) == 64, "wallet-rpc: the primary payment has a main key only")

    # ── The engine, on the same file ──
    run = subprocess.run([DRIVER, wallets, "a", PASSWORD, f"http://127.0.0.1:{node}", MESSAGE, foreign, t1, t2],
                         capture_output=True, text=True, timeout=600)
    line = [l for l in run.stdout.splitlines() if l.startswith("{")]
    if run.returncode != 0 or not line:
        print(run.stdout[-4000:], run.stderr[-4000:])
        raise RuntimeError(f"driver exited {run.returncode}")
    e = json.loads(line[-1])
    with open(f"{WORK}/engine.json", "w") as f:
        json.dump(e, f, indent=1)
    check(e["open"]["ok"] and e["synchronized"], "engine: opened the wallet-rpc wallet and synchronized")

    for t in (t1, t2):
        r = e["txKeys"][t]
        check(r["ok"] and r["result"] == {"txid": t, "txKey": rpc_keys[t]},
              f"revealTxKey({t[:8]}) is get_tx_key's tx_key byte for byte")

    outs = e["outputs"]["result"] if e["outputs"]["ok"] else []
    check(len(outs) == len(rpc_in) > 0, f"receivedOutputs: {len(outs)} outputs, incoming_transfers {len(rpc_in)}")
    mismatched = []
    for i, (o, r) in enumerate(zip(outs, rpc_in)):
        want = {"index": i, "txid": r["tx_hash"], "pubKey": r["pubkey"], "keyImage": r["key_image"],
                "amount": str(r["amount"]), "account": r["subaddr_index"]["major"],
                "subaddrIndex": r["subaddr_index"]["minor"], "spent": r["spent"], "frozen": r["frozen"],
                "unlocked": r["unlocked"], "blockHeight": r["block_height"], "globalIndex": r["global_index"]}
        got = {k: o.get(k) for k in want}
        if got != want:
            mismatched.append((i, got, want))
    check(not mismatched, "receivedOutputs matches incoming_transfers field for field, in order"
          + (f": {mismatched[:2]}" if mismatched else ""))
    check(any(o["spent"] for o in outs) and any(o["subaddrIndex"] for o in outs),
          "receivedOutputs covers spent outputs and subaddresses")
    # outputIndex: incoming_transfers has none; each one-time key must be that output of its tx.
    txs = post(node, "/get_transactions", {"txs_hashes": sorted({o["txid"] for o in outs}), "decode_as_json": True})["txs"]
    keys = {}
    for t in txs:
        vout = json.loads(t["as_json"])["vout"]
        keys[t["tx_hash"]] = [v["target"].get("tagged_key", v["target"].get("key", {})) for v in vout]
        keys[t["tx_hash"]] = [k["key"] if isinstance(k, dict) else k for k in keys[t["tx_hash"]]]
    check(all(keys[o["txid"]][o["outputIndex"]] == o["pubKey"] for o in outs),
          "receivedOutputs: each pubKey is output outputIndex of its transaction")

    s = e["signed"]["result"] if e["signed"]["ok"] else {"offset": -1, "signedKeyImages": []}
    ski = s["signedKeyImages"]
    check(s["offset"] == rpc_ki.get("offset", 0), f"exportSignedKeyImages: offset {s['offset']}, wallet-rpc {rpc_ki.get('offset', 0)}")
    check([k["keyImage"] for k in ski] == [k["key_image"] for k in rpc_ki["signed_key_images"]],
          f"exportSignedKeyImages: the {len(ski)} key images are export_key_images', in order")
    check([k["keyImage"] for k in ski] == [o["keyImage"] for o in outs][s["offset"]:],
          "exportSignedKeyImages: entry i is receivedOutputs' output offset + i")
    check(all(len(k["signature"]) == 128 and len(r["signature"]) == 128 for k, r in zip(ski, rpc_ki["signed_key_images"])),
          "exportSignedKeyImages: signatures are 64 bytes in hex, as export_key_images'")
    check(e["signedNew"]["ok"], "exportSignedKeyImages(all=false) answers: " + json.dumps(e["signedNew"])[:200])

    for k, v in e["refused"].items():
        check(not v["ok"], f"refused: {k}: {v.get('error')}")
    check(not e["closed"]["ok"], f"receivedOutputs with no wallet: {e['closed'].get('error')}")

    # ── Message signatures, checked by wallet2's verify (in another wallet: it needs one open) ──
    rpc(w, "open_wallet", {"filename": "other", "password": PASSWORD})
    sm = e["signed_messages"]
    check(sm["primary"]["ok"] and sm["primary"]["result"]["address"] == primary,
          "signMessage with no address signs with the primary address")
    check(sm["subaddress"]["ok"] and sm["subaddress"]["result"]["address"] == subs[0],
          "signMessage signs with a subaddress it is given")
    check(rpc_sig.startswith("SigV2"), "wallet-rpc's sign returns a SigV2 signature")
    for label, signer, sig in [("wallet-rpc sign", primary, rpc_sig)] + [
            (f"signMessage ({k})", v["result"]["address"], v["result"]["signature"]) for k, v in sm.items() if v["ok"]]:
        good = rpc(w, "verify", {"data": MESSAGE, "address": signer, "signature": sig})["result"]
        check(sig.startswith("SigV2") and len(sig) == len(rpc_sig) and good["good"] and good["signature_type"] == "spend"
              and good["version"] == 2, f"{label}: verify says good, spend key, version 2")
        bad = rpc(w, "verify", {"data": MESSAGE + ".", "address": signer, "signature": sig})["result"]
        check(not bad["good"], f"{label}: verify refuses it for another message")

    # ── The signatures, checked by wallet2: a view-only wallet imports them ──
    rpc(w, "generate_from_keys", {"filename": "v", "address": address, "viewkey": view, "password": PASSWORD,
                                  "restore_height": 0})
    rpc(w, "refresh")
    bad = [dict(k) for k in ski]
    bad[0]["signature"] = ("0" if bad[0]["signature"][0] != "0" else "1") + bad[0]["signature"][1:]
    to_rpc = lambda l: [{"key_image": k["keyImage"], "signature": k["signature"]} for k in l]
    r = rpc(w, "import_key_images", {"offset": s["offset"], "signed_key_images": to_rpc(bad)}, allow_error=True)
    check("error" in r, "a view-only wallet refuses a flipped signature: " + json.dumps(r.get("error"))[:120])
    r = rpc(w, "import_key_images", {"offset": s["offset"], "signed_key_images": to_rpc(ski)}, allow_error=True)
    check("result" in r, "a view-only wallet imports the engine's signed key images: " + json.dumps(r)[:200])
    bal = rpc(w, "get_balance")["result"]
    check("result" in r and r["result"]["unspent"] == bal["balance"], f"and its balance is then their unspent sum ({bal['balance']})")


try:
    os.makedirs(WORK, exist_ok=True)
    main()
finally:
    for c in children:
        c.terminate()
    for c in children:
        try:
            c.wait(timeout=20)
        except subprocess.TimeoutExpired:
            c.kill()

print(f"\n{'all checks passed' if not failures else str(len(failures)) + ' FAILED'}")
sys.exit(1 if failures else 0)
