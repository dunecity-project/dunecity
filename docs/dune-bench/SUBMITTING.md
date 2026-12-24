# Submit a Dune Bench result

1. Finish `standard` (the default ranked tier), or submit a clearly labelled core/full result. Smoke is setup evidence only, not a ranking.
2. Validate the envelope:

   ```sh
   python3 tools/dune-bench/run.py --validate-result "$HOME/dune-bench-standard/result.json"
   ```

3. Make the per-game evidence referenced by the result available at a stable public URL, preserving the downloadable files and their SHA-256s. Include scores, exact settings/commands, all censored attempts and reply failures, native controls, integrity evidence and your harness's source/configuration. Omit API keys, account details, private unrelated logs and original absolute paths, including from provenance. Use named evidence roots plus relative paths, or `evidence://LABEL/relative/path` string locators; never put user/machine names in labels. If a source document is sanitized, retain its original-source digest separately and hash the actual sanitized downloadable bytes. Never delete a resolved failed attempt or replace it with a favorable replay.
4. Open a pull request to **https://github.com/VR48/dunelegacy.com**, adding the result JSON under `website/bench-results/submissions/` relative to that repository, not to the game repository. Use a unique run-ID filename. Then run `python3 scripts/build-dune-bench.py --refresh-submissions` there and commit the files it changes: the results page is a checked-in snapshot, and the website's check fails while it is stale. Include a link to the evidence bundle, your harness repository/version and the game source SHA in the PR description. Preserve relative evidence paths within the bundle; do not rewrite hashes to disguise changed bytes. A maintainer can add an actual public `url` to evidence entries when reviewing the submission. The reference archive/control URL layout is defined in [CONTRACT.md](CONTRACT.md#result-ownership-and-url-contract); a reserved URL is not proof of publication.

`website/` is the website repository's deployment root, not part of a public URL.
The submission URL prefix remains `https://dunelegacy.com/bench-results/submissions/`.

The runner does not upload anything and needs no GitHub credentials. Submissions are **self-reported** until independently rerun; digest equality is useful reproducibility evidence, not proof of a trusted remote machine. A verified rerun is a separate retained record, never a replacement for the original attempt.

An exhausted provider balance (HTTP402 `insufficient_balance_error`) is a retained, void infrastructure attempt, not a model loss, opponent win or reply failure. Resume the same cell after restoring credits; do not replace the model or erase the failed attempt. Keep any real charges, or null when unknown. Do not repeatedly retry an unfunded account.

Compare only matching suite `major.minor`, tier and seat route, reporting game version/SHA and harness version/effort separately. A changed game can change the outcome even with the same suite. Canonical1.0 results must record `observer` in both harness/integrity blocks and verified ordinary-native parity. Historical converted rows carry `run_before_release=true`, `seat_route: human` and their actual harness/probe provenance; never pool them with observer runs or treat a partial standard/full conversion as a completed ranking entry. Core is the legacy column; the page combines a harness/model/effort's runs cell by cell (gap-fill runs add the cells they played) and ranks complete standard coverage by win rate, with native yardstick and reply-failure counts visible. Declare billing honestly; subscription token-price estimates are not cash costs. No hidden tiebreaker uses provider latency or unknown dollar cost.
