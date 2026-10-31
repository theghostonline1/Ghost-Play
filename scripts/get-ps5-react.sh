#!/usr/bin/env bash
# Fetches PS5 React (GPLv3, half144 and PS5 React contributors) at the commit Ghost Play builds
# against into ./ps5-react and applies Ghost Play's changes to it (ps5-react.patch).
set -euo pipefail
cd "$(dirname "$0")/.."
COMMIT=9346502
[ -d ps5-react ] || git clone https://github.com/half144/ps5-react.git ps5-react
git -C ps5-react checkout -q "$COMMIT"
git -C ps5-react apply --check ../ps5-react.patch 2>/dev/null && git -C ps5-react apply ../ps5-react.patch
echo "ps5-react ready at $COMMIT with ps5-react.patch applied; follow its README to set up its .venv and npm packages"
