#!/bin/bash
# Runs one test script. Its summary, or the end of its output when it fails, is shown on the GitHub page.
log=$(mktemp); bash "$@" 2>&1 | tee "$log"; r=${PIPESTATUS[0]}
one() { sed 's/%/%25/g' | tr '\r' ' ' | sed ':a;N;$!ba;s/\n/%0A/g'; }
if [ "$r" = 0 ]; then t=$(grep -E '^(== summary|needs at least)|of the screen shows' "$log" | one); [ -n "$t" ] && echo "::notice title=$TITLE::$t"
else echo "::error title=$TITLE::$( (grep -E '(error|Error|ERROR|undefined reference|not found)' "$log" | cut -c1-400 | head -25; echo ...; tail -c 1500 "$log") | one)"; fi
exit "$r"
