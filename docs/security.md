# Security notes

## Session and request rules

- **Tokens bind the account, not just the name.** A JWT carries `sub`
  (username), `uid` (immutable `users.id`), `ver` (token version) and `guest`.
  Verification rejects a token whose `uid` or `ver` does not match the row, and
  rejects every non-guest token whose account no longer exists. Any path that
  bumps `token_version` (reset, revoke, bulk delete) must also drop the cached
  version: `AuthService::InvalidateTokenVersion` or
  `ClearTokenVersionCache`.
- **State-changing HTTP requests are same-origin.** `POST`, `PUT`, `PATCH` and
  `DELETE` need an `Origin` that matches the `Host` header, or an entry in
  `WS_ALLOWED_ORIGINS`; requests without `Origin` (curl, native) are allowed.
  This is the CSRF defence, and it is why `ws_token` may stay
  `SameSite=None`.
- **Prefer `auth_token`.** It is `SameSite=Strict`; `ws_token` is the fallback
  for guests and embeds. Reading `ws_token` first let a cross-site write
  authenticate.
- **The client IP is normalised once.** uWebSockets reports IPv4 peers as the
  fully expanded IPv4-mapped form (`0000:...:ffff:7f00:0001`), so
  `http::UnwrapIpv4MappedIpv6` handles both that and `::ffff:1.2.3.4`. IPv6
  limit keys collapse to the /64 through `http::IpThrottleKey`.
- **Writes need a verified member.** Lobby deck actions, economy, avatar
  saves and payouts check `AuthService::IsFullMember`; an unverified account
  can play but cannot write.
- **Workshop moderation has an operator allowlist.** `UNI_OPERATOR_USER_IDS`
  is a comma-separated list of account ids, read once at startup and empty by
  default. Every `/workshop/moderation/*` route answers 404 to any other
  caller, signed in or not, so the surface is invisible rather than forbidden.
  With the Workshop off, a caller who is no operator still gets the same bare
  404. An operator may read the preview and the art only of a public or friends
  item that is in review or has been (draft, published, rejected, taken down),
  never of a private, whitelist or blocked one. An operator account cannot
  approve its own item. Each approve, reject, takedown, block, revert and
  rollback writes one `workshop_audit` row in the same transaction as the
  change; the reason (500 bytes at most) is shown to the item owner and to no
  one else, and must be rendered as text, never as HTML. The internal
  `UNI_MOD_REVIEW_TOKEN` routes write the same rows with actor 0: that is the
  system, and no account has id 0 (operators are above 0). Every status or
  served-bytes change by an operator or the script is audited; draft status
  set by the owner (a new upload, or a move to public or friends of bytes that
  no approval covers) is a submission, not a decision, and has no audit row.
  New bytes never keep `published`: an upload, a rollback or a visibility
  change goes back to `draft`, and only the approve path writes `published`.
  A rejected or taken-down item is unusable by anyone but its owner on every
  visibility. A blocked item stays blocked after an upload. Audit rows are
  kept forever and never purged; the table has no foreign key, so a row
  outlives a deleted mod or user.

## Third-party scripts and SRI

`frontend/index.html` loads Google AdSense (`pagead2.googlesyndication.com`) and
gtag (`www.googletagmanager.com`) from Google's CDNs. Both scripts are
versionless and change server-side, so Subresource Integrity hashes cannot be
maintained. They are instead constrained by the Traefik CSP
(`uni-infra/oci/docker-compose.yml`, `sec-headers` middleware), which allowlists
only `googletagmanager.com`, `google-analytics.com` and the AdSense CDNs.

If a script is ever self-hosted, add an `integrity="sha384-..."` attribute.

## CSP rollout status

The CSP in `uni-infra/oci/docker-compose.yml` (`sec-headers` middleware) is
currently shipped as **Report-Only**
(`headers.contentSecurityPolicyReportOnly`), so violations are reported but not
blocked. This is deliberate: this policy is new and its observation window is
deploy-gated, so it must collect violation reports across a full release cycle
before it can safely block traffic.

**Follow-up (deferred):** after one release cycle with no unexpected
violations, rename `headers.contentSecurityPolicyReportOnly` to
`headers.contentSecurityPolicy` in `uni-infra/oci/docker-compose.yml` to enforce
the policy. Do not flip to enforcement before that window is clean.
