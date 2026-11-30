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
  The operator may read the art of an item still in review. Each approve,
  reject and takedown writes one `workshop_audit` row in the same transaction
  as the status change; the reason is shown to the item owner and to no one
  else. The internal `UNI_MOD_REVIEW_TOKEN` routes stay for scripts and funnel
  a publish through the same audited path.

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
