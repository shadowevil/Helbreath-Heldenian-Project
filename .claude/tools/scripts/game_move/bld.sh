#!/bin/bash
cd C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project
T=.claude/tools/scripts/game_move
python $T/hashsrc.py $T/h_$1.json
powershell -ExecutionPolicy Bypass -File sources/build.ps1 -Target Server -Config Debug -NoDeploy > $T/build_$1.log 2>&1
echo exit=$?
python $T/hashsrc.py $T/h_$1.json cmp
tail -3 $T/build_$1.log
grep -E "error|warning C" $T/build_$1.log | sort -u | head -20
