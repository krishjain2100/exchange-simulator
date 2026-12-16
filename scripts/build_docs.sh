#!/bin/bash
# Builds docs/architecture.pdf from docs/architecture.tex. Needs tectonic.
set -euo pipefail
cd "$(dirname "$0")/../docs"
tectonic architecture.tex
