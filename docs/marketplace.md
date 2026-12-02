# Marketplace

The project defines formats and checks; it does not operate a marketplace and ships no key.

- `tools/index.py build|verify|accept`: a signed index of packages (hash, rights, licences, signer key) with a ban list
  for packages and keys. A host accepts a package only when the index signature is valid, the package is listed with
  this hash, and neither the package nor its key is banned.
- `tools/submit.py`: the automatic part of a submission check: licences from allowed lists, no prices or payment links in
  any text, no number block used twice, no id twice, and the review level that the rights require.
- Operators trust only keys they entered themselves. Every operator can run their own marketplace with their own key.

## Hosted marketplaces (index header, interface, planning)

A marketplace that is run as a service adds three things.

**Index header.** `serial` (rising; a panel never accepts a smaller one than it has seen), `issued_at` and `expires` (unix
seconds, at most seven days apart; an expired index is not used and nothing new is installed, installed addons keep
running), and the key rollover fields. `next_key`, announced by an index the current key signed, joins the key ring; a
later index with `retire_key` (a key id) drops the old key; the ring holds two keys at most, and an index cannot retire its
own signer (`index.rollover`). `tools/index.py verify --fresh` requires the header. Each version also lists `requires`,
`optional`, `conflicts`, `group`, `restart`, and an English `title` and `summary`, so a panel decides without opening a
package. Descriptions, images and ratings of the detail endpoints are display only; rights, API level, hash and
dependencies come from the signed index.

**Interface.** `spec/market-api.yaml` (OpenAPI 3.1) lists the endpoints a panel uses: meta, index, search, details,
reviews, pairing, the installed-addons report, own review, reports, and static package files. `spec/market_cases.json`
holds request and response examples, valid and invalid; `tests/python/test_market_api.py` checks the specification
against them, and a service or panel can run the same cases. Signed requests carry `M2A-Key`, `M2A-Date`, `M2A-Nonce` and
`M2A-Signature`.

**Planning.** `resolve.plan_install(state, installed, candidates, wanted, api_level, core)` turns a wish ("install a",
"update b to 2.0.0") into an ordered plan from index entries, or says why it cannot be done (`api`, `dependency`,
`conflict`, `group`, `cycle`, `missing`). The cases are `spec/plan_cases.json`.
