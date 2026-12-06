# Audience: what is built, what is proposed, what we need from the backend

Draft for discussion. Nothing here has been sent or filed. Items marked PROPOSED have no live backend.

## Built (client side, in this PR)

| Capability | API | Notes |
|---|---|---|
| Attribution (UTM, click ids, install referrer, ATT, SKAdNetwork register + update) | `HandleDeepLink`, `RequestTrackingAuthorization`, `UpdateSkanConversionValue` | Consent-gated; no ATT prompt unless the game asks. |
| SKAN from settings | `SkanRules` (event name, fine, coarse, lock, min `value`) | Fires from tracked events; no new wire event. |
| Event blocking | `BlockedEvents` | Local, by name. |
| Push events | `RegisterPushToken`, `SetPushPermission` | Token at Full only; permission at Anonymous+. Wire shape below is PROPOSED. |
| Setup self-check | `GetStatus().Warnings`, logged at Init | Missing key, http base URL, Full default, attribution without provider, bad SKAN rules. |
| Restrictive remote config | `bFetchRemoteConfig` (off by default) | Can only switch off, block, slow, set SKAN rules. Needs the endpoint below. |

## Backend asks (PROPOSED, to confirm)

1. `GET /v1/audience/config` with the publishable-key header. Reply:
   `{"enabled":bool,"flushIntervalSeconds":int,"blockedEvents":[name],"skanRules":[{"event":name,"fine":0-63,"coarse":"low|medium|high","lockWindow":bool,"minValue":number}]}`.
   Any field optional; unknown fields ignored. 404 means "no config".
2. Accept `push_token_registered {provider: "apns"|"fcm", token}` and `push_permission_changed {granted}` as event names, or tell us where tokens should live instead.
3. Campaign parameter names for push-open and webstore links (we currently reuse the UTM allow-list).
4. Confirm `engine_version`, and `playstation`/`xbox`/`switch` distribution platform values.

## Not built, by design

Session activity, batch transactions, HTTP timeout/retry policy, Android backup exclusion, platform allow-lists. Revisit when a product need appears.

## Open questions

- Hosted vs in-game wallet confirmation: needs a sandbox test of whether an in-game "yes" can complete a confirmation the guardian requires.
- Whether to drop the in-game confirmation dialog (about 150 lines).
- Privacy labelling of Anonymous-mode device data.

## Linear issue drafts (not created)

- Backend: `/v1/audience/config` endpoint (schema above).
- Backend: accept push events or define token storage.
- SDK: Unity/TypeScript parity for blocked events, SKAN rules, push events, status.
