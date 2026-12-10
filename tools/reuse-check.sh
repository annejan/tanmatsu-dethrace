#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
#
# `reuse lint` for this repository, with one exception. `reuse lint` skips
# the submodules, so a licence that only submodule files use counts as
# unused: LGPL-2.1-or-later (libsmacker), BSD-3-Clause (inih) and Unlicense
# (stb_vorbis) in dethrace, and BSD-2-Clause in port-kit. Their texts must
# stay in LICENSES/, because they go into metadata/LICENSE with the app.
# Everything else must be compliant.
#   tools/reuse-check.sh

set -euo pipefail
cd "$(dirname "$0")/.."

for l in LGPL-2.1-or-later BSD-3-Clause BSD-2-Clause Unlicense; do
    test -f "LICENSES/$l.txt" || { echo "LICENSES/$l.txt is missing"; exit 1; }
done

# reuse lint exits 1 on any finding: the check below decides.
report=$(reuse lint --json || true)
printf '%s' "$report" | python3 -c '
import json, sys
SUBMODULE_ONLY = {"LGPL-2.1-or-later", "BSD-3-Clause", "BSD-2-Clause", "Unlicense"}
report = json.load(sys.stdin)
problems = {k: v for k, v in report["non_compliant"].items() if v}
unused = set(problems.pop("unused_licenses", []))
if unused - SUBMODULE_ONLY:
    problems["unused_licenses"] = sorted(unused - SUBMODULE_ONLY)
if problems:
    print(json.dumps(problems, indent=2))
    sys.exit(1)
print("REUSE: compliant (some licences are used by submodule files only)")
'
