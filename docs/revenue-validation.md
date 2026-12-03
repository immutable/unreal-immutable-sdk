# Revenue validation: what it needs

**Status: proposal. Nothing is built, because the blocking piece is backend, not client.**

## The problem

The `purchase` event is self-reported. Anyone who can call the SDK (or replay the HTTP request with a publishable
key) can claim any `value` and `currency`. Attribution vendors close this with *validate and log*: the client sends
proof of the store purchase, and the server checks it with Apple or Google before counting the revenue.

## Why the client cannot do it alone

A client-side check is only a check by the code the attacker controls. Validation has to happen on a server that holds
the store credentials (App Store Server API key, Google Play Developer API service account).

## What the backend would have to accept

| Store | Proof to send | Server checks with |
| --- | --- | --- |
| Apple | StoreKit 2 transaction ID (and the signed JWS if it is kept) | App Store Server API |
| Google Play | `purchaseToken` plus `productId` and package name | Play Developer API |
| Steam / Epic | the order or transaction ID | their order APIs |

Open points for the backend team:

1. **Field names and a `validated` flag** on the purchase message. The current contract has `transaction_id` only.
2. **Size.** The documented backend field limit is 256 characters (`kMaxFieldLength`). Apple's signed transaction is
   several KB, so it needs either a larger field or the transaction ID alone with the server fetching the rest.
3. **Who owns store credentials** per game, and where they are configured.
4. **What a failed validation does:** drop the event, or keep it flagged unvalidated.
5. **Privacy:** receipts identify a purchase and an Apple/Google account, so they should follow the Full-consent rule.

## Client work once that exists

Small: optional `store` and `receipt` (or token) fields on `PurchaseEvent`, gated on Full consent, with tests in the
core. The platform pieces that read a StoreKit or Play Billing purchase belong to the game's store integration, not
this SDK.
