# Revenue validation: the contract the SDK is built to

**Status: client built, backend does not exist. Every field name below is a proposal pending backend confirmation.**

## The problem

The `purchase` event is self-reported. Anyone who can call the SDK, or replay the HTTP request with the publishable
key, can claim any `value` and `currency`. A client-side check is only a check by code the attacker controls, so
validation has to run on a server that holds the store credentials.

## Rollout

Start with Path B: it needs a server-side validator but no webhook setup per game. Games that want refunds,
renewals and no forgeable client signal then opt in to Path A. The client supports both with no change, since
the proof fields are optional and `GetPurchaseAccountId` is independent. Neither path trusts the game client: the
publishable key is public, so validation must be server-side either way.

## Path B (start here): client-sent proof

The backend looks the purchase up with the store, so it needs an ID to look up and no per-game webhook setup. It is also the only option for Steam and Epic, which have order APIs but no push. `PurchaseEvent` takes optional
properties, all strings, each truncated to 256 characters (`kMaxFieldLength`):

| Property | Meaning |
| --- | --- |
| `store` | `apple`, `google`, `steam` or `epic`. Anything else is rejected by the SDK. |
| `product_id` | The store's product identifier. |
| `transaction_id` | Existing property. The store transaction or order ID. |
| `original_transaction_id` | Apple: ties renewals to the first purchase. **Full consent only.** |
| `purchase_token` | Google Play purchase token. **Full consent only.** |
| `environment` | `production` or `sandbox`, so test purchases never count as revenue. |

`original_transaction_id` and `purchase_token` identify a store account, so `Client::Track` removes them from a
`purchase` event below Full consent. `store`, `product_id` and `environment` are not personal and follow ordinary
Anonymous-level tracking. Apple's signed JWS is several KB and is deliberately not supported: send the transaction
ID and let the server fetch the rest from the App Store Server API.

Blueprint: `TrackPurchaseWithProof`. C++ core: set the fields on `PurchaseEvent`.

## Path A (upgrade): the backend listens to the stores

The backend subscribes to **App Store Server Notifications V2** and **Google Play Real-time Developer Notifications**
for each game. The client sends no receipt at all. It only has to let the backend join a store notification to a
player:

1. The game calls `GetPurchaseAccountId` (core: `Client::PurchaseAccountId`), which returns the Audience anonymous
   ID (empty at consent None).
2. The game passes it to the store when it starts the purchase: Apple `appAccountToken` (must be a UUID, and the
   anonymous ID is one) or Google `obfuscatedExternalAccountId` (up to 64 characters).
3. Every store notification carries that token back. The backend validates the notification signature, looks up the
   anonymous ID, and writes a **validated** purchase against that player.

Why this is the better path: nothing forgeable crosses the client, there are no multi-KB receipts to send, refunds
and renewals arrive for free, and no receipt or store account ID ever leaves the device.

The client's `purchase` event is then an optimistic, unvalidated signal. The backend should treat the store
notification as the source of truth and reconcile.

## What the backend must decide

1. **Field names and a `validated` flag** on the stored purchase. Everything above is a proposal.
2. **Who owns store credentials** per game (App Store Server API key, Play service account) and where they are
   configured.
3. **Failed validation:** drop the event, or keep it flagged unvalidated.
4. **Path A needs the join:** the anonymous ID must be queryable from a store notification, including after the
   player gives Full consent and is identified.
5. **Consent changes:** a player who moves to None has their anonymous ID reset, so later notifications for old
   purchases no longer join. Decide whether that is acceptable.

## Future: app pairing and attestation (2.1 or later, not built)

The store data already pins a purchase to the right app, and the backend can enforce that. Stronger pairing between a
publishable key and an app is deliberately left for later, and can be added without a breaking change:

- **App allow-list.** The backend registers a bundle ID, package name or Steam app ID against each key and rejects
  a mismatch. On the client that is one new optional `Config` field (for example `app_id`) sent in the message
  `context`, which already accepts extra members. It is self-reported, so it only stops casual reuse of a leaked key.
  For purchases, check the `bundleId` in Apple's signed transaction or the package name in Google's purchase against
  the app registered for the key. That check cannot be forged without a real purchase and needs no client change.
- **Attestation.** Apple App Attest or DeviceCheck, Google Play Integrity, Steam session tickets, Epic EOS tokens.
  Follow the `IAttributionProvider` pattern: a new optional provider pointer on `Config` (null by default, platform
  glue supplies it), and the token goes out in a request header or the message `context`. Costs: platform glue per
  store, a token exchange on the event path, and no device-free way to test it.

Why this is non-breaking: `Config` is a struct of defaulted members and the Unreal settings are `UPROPERTY`
additions, so a new optional field changes nothing for existing callers. Old clients never send it, so the backend
has to treat the app identifier and attestation as optional until it chooses to require them.

## Not built

Reading the purchase from StoreKit or Play Billing is the game's store integration, not this SDK. There is no
receipt validation in the client and there never should be.
