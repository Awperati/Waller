#!/bin/bash
# Runs one test script and shows the end of its output on the GitHub page when it fails.
log=$(mktemp); bash "$@" 2>&1 | tee "$log"; r=${PIPESTATUS[0]}
[ "$r" = 0 ] || echo "::error title=$TITLE::$( (grep -E '(error|Error|ERROR|undefined reference|not found)' "$log" | cut -c1-400 | head -25; echo ...; tail -c 1500 "$log") | sed 's/%/%25/g' | tr '\r' ' ' | sed ':a;N;$!ba;s/\n/%0A/g')"
exit "$r"
