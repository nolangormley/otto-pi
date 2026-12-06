# Repository rulesets

The rulesets applied to this repo on 2026-12-06:

- `ruleset-main.json`: `main` and `fix/desktop-build` take changes only through a PR (no approval required), with no force-push and no deletion.
- `ruleset-all-branches.json`: no force-push and no deletion on any branch.

Repository admins can bypass both. To recreate them (for example on a fork), install the GitHub CLI, log in, and run `sh apply-rulesets.sh` from this folder.
