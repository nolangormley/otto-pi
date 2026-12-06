#!/bin/sh
# Run on your Mac from this folder (needs the GitHub CLI: brew install gh && gh auth login).
set -e
for f in ruleset-main.json ruleset-all-branches.json; do
  gh api -X POST repos/nolangormley/otto-pi/rulesets --input "$f" --jq '"created: \(.name)"'
done
