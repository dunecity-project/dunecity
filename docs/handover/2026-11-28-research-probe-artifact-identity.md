# Research probe artifact identity

## Acceptance

Main, for Stefan: “Fix that (same toolchain, path-independent build) so capacity can be shared safely.” The same immutable source and worker configuration must produce the same complete native probe SHA-256 on all three AWS workers; game logic, assertions and strict mixed-artifact score rejection must not change. “Until then, pin research arms to one host” was superseded by authorization to use all three again after byte equality is proven.

## Root cause and affected evidence

This was not `--machines aws` prefix matching. ClusterInfra explicitly widened accepted scopes with `allow-host` at 20:00:39 AEDT. The complete audit records 29 jobs and 35 extension events: 18 targeted CTests, five EconomyFirst arms, six Infantry arms. All six audited Infantry arms contain three recorded probe hashes. Legacy EconomyFirst CSVs lack per-game probe hashes; no hash may be retroactively assigned to their rows. Retained exact-e49d7fad worker probes additionally differ between aws-mel2 and aws-mel4.

For Infantry source d3cc0c3610e081ae57631e3248c116a3e34ca25c, compiler/configuration/harness/native-key inputs match across workers. The complete ELF sections match except the GNU build ID and exactly 16 read-only-data bytes: random eight-character staging directory suffixes in `balance-{main,game}.cpp` diagnostic `__FILE__` strings. The executable instruction sections are identical, but that is not permission to relax artifact identity or score mixed arms. Rebuilding on one host alone does not establish a stable artifact.

## Fix and proof

`run-campaign-balance.py` adds Linux-only `-ffile-prefix-map` and `-fmacro-prefix-map` for both absolute and ccache-rewritten build-relative staging paths. The stable diagnostic prefix is `tests/ai/generated`. Flags enter the compile recipe/cache key before derived compilation commands, so generated game translation units inherit them. macOS and Windows commands, game code and assertions are unchanged; the held Mini performance bridge is not imported.

Immutable fix 0a53f62cf901a3553f92f8808f939cbc11c1d832 (parent 51cdb57747c2358f793f292cfe3d08b2d68e35c2) passed:

| Worker | Independent tree | Full probe bytes | SHA-256 |
| --- | --- | ---: | --- |
| aws | w6 | 18,334,032 | 88613992fb3d7466b559e7b84719eceac11fd2f82c0d5ecc3bf237ad9a8eabf8 |
| aws-mel2 | w4 | 18,334,032 | 88613992fb3d7466b559e7b84719eceac11fd2f82c0d5ecc3bf237ad9a8eabf8 |
| aws-mel4 | w1 | 18,334,032 | 88613992fb3d7466b559e7b84719eceac11fd2f82c0d5ecc3bf237ad9a8eabf8 |

Real bounded games finished 2/2 without errors on each worker: `20261128T215545-probe-repro-aws-1e25dc`, `20261128T215545-probe-repro-mel2-f7950b`, `20261128T215545-probe-repro-mel4-ff80e1`. These are artifact/startup proofs, not balance or feature-activation experiments. CTest `20261128T215545-probe-repro-contract-90109c` passed `probe_wrapper_lifecycle` in 5.9 seconds, including real two-translation-unit compilation across three roots and absolute/relative input spellings with identical resulting bytes. Integrator landed the mapping as 9d5f3458298d72b908c020c66ba87257edb5a1e7.

Authority is the configured Linux/AArch64 AWS toolchain and exact source above, not arbitrary platforms, debug configurations, future compiler changes or a combined release qualification.

## Operational cutover

Use a new immutable, mapping-fixed source and explicitly declare the intended scope when admitting new arms: `--machines aws aws-mel2 aws-mel4` after artifact identity is established, or a literal single host. Do not widen an accepted game/research scope. Preserve contaminated legacy results as invalid-for-paired-scoring evidence; never pool their seeds or weaken hash checks.

Runner f31e8ee6c019df4efa38e561c5dc286cb25679d0 refuses game-job `allow-host` expansion. Its `pin-host JOB HOST` only narrows active game routing to an already allowed host, clears pending retry preferences outside that host and serializes against new admissions. Running units, inputs, results and priorities remain unchanged. Narrowing is explicitly not artifact-equivalence proof. Its 76 affected tests passed in 0.868 seconds. Deployment to Mini/all three AWS workers completed 22:02:58–22:03:35 AEDT after 681/681 preflight tests in 32.240 seconds. Exact-controller reload completed 22:05:21–22:06:01 after 681/681 tests in 30.055 seconds; controller PID 91687 became 66740, with no native unit killed.

## Evidence paths

Under `/Users/stefan/Documents/projects/outputs/aws-fleet-20261128/`:

- `allow-host-artifact-audit.{json,tsv}` — all affected job IDs, scope changes and recorded-hash authority.
- `probe-rodata-differences.json`, `probe-artifact-section-audit.json`, `probe-cache-input-audit.json` — exact differing bytes and input identity.
- `economy-stored-probe-audit.json` — retained e49d7fad probes; not per-row retroactive identity.
- `probe-cross-host-proof-0a53.json` — actual full probes, source/configuration attestations and real game outcomes.
- `linux-probe-staging-prefix-map.patch` — mapping plus native contracts.
- `probe-metadata-live-proof-6c6d.json` — two real game rows carrying the actual executable digest.
- `vanilla-probe-hash-after-0a53.patch` — metadata-only follow-on, not the full alternative branch.

Legacy vanilla CSVs remain hash-unknown. `vanilla-match.py` now hashes the actual supplied executable with the existing coherent file-digest helper before playing and appends `probe_hash` to `games.csv`; schema migration leaves old rows blank, never backfilled from a current cache or source SID. Immutable candidate 6c6d57cadba40b2992d84534fcc857a3847388e8 passed `20261128T220101-probe-artifact-metadata-contract-578006` (1/1 CTest, 5.9 seconds) and `20261128T220101-probe-artifact-metadata-live-b8f656` (2/2 real games). Both actual rows recorded the same 88613992… hash as the three full probes above. Integrator landed only the metadata delta after the mapping as 670c64157151b356a82a1c5ddb4328ac1707286b; the full alternative branch and held performance bridge were not imported.

For another source/configuration, require one actual digest within and between its paired arms; do not hard-code this proof's digest across different game code. The mapping plus byte-hash recording enables authoritative new evidence; it does not rehabilitate contaminated historical arms or qualify future releases.
