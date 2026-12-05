#!/usr/bin/env bash
# Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
# SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
# Uso: scripts/bump-version.sh 0.2.0
# Aggiorna VERSION + CHANGELOG, crea commit e tag vX.Y.Z (il push del tag avvia la release).
set -euo pipefail
cd "$(dirname "$0")/.."
NEW="${1:?Specifica la nuova versione, es. 0.2.0}"
[[ "$NEW" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "Non e' SemVer: $NEW"; exit 1; }
OLD="$(tr -d '[:space:]' < VERSION)"
git diff --quiet && git diff --cached --quiet || { echo "Working tree non pulito"; exit 1; }
echo "$NEW" > VERSION
sed -i.bak "s/^## \[Unreleased\]/## [Unreleased]\n\n## [$NEW] - $(date +%Y-%m-%d)/" CHANGELOG.md && rm CHANGELOG.md.bak
git add VERSION CHANGELOG.md
git commit -m "Release v$NEW"
git tag -a "v$NEW" -m "Spectra by SinnerboyGG v$NEW"
echo "Versione $OLD -> $NEW. Pubblica con: git push && git push origin v$NEW"
