# Passport harness

Manual, macOS-only. Runs the real `AuthClient` and `WalletClient` against the **live sandbox** Immutable, Magic and relayer services. It answers what the fakes cannot: do these services accept a non-browser caller? Refuses `--mainnet`. Tokens stay in memory; nothing is written to disk.

```bash
cmake -S Tools/passport-harness -B /tmp/hb -G Ninja && cmake --build /tmp/hb
/tmp/hb/passport_harness --client-id <sandbox client id> --redirect-uri <registered redirect URI>
```

It prints a login URL. Open it, sign in with a **test account**, then paste the URL the browser lands on (the redirect; the page may fail to load, copy it from the address bar). After that, type `METHOD [JSON params array]`:

```
eth_requestAccounts          # first run registers the wallet: this talks to the TEE and the Passport API
eth_chainId
eth_getBalance ["0x...","latest"]
personal_sign ["hello","0x<your wallet>"]
```

`HARNESS_TRACE=1` prints each HTTP call's URL and status (never bodies or tokens). The redirect URI must be registered for the client in Immutable Hub.
