#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
#
# coverage.sh <source>... - what `make coverage` ran of each source file: the counters of the unit tests (obj/cov) and of the
#                           functional tests (obj/covPlugin), line by line together
#
# A line counts as run when either ran it. Two builds have different objects, so gcov gives each its own text: the two
# are put together here into obj/coverage/<source>.gcov, gcov's format. Prints per file the share run and its lines.
#
set -euo pipefail

mkdir -p obj/coverage

for src in "$@"; do
  name=$(basename "$src")

  : > "obj/coverage/$name.parts"
  for dir in obj/cov obj/covPlugin; do
    if [ -f "$dir/${src%.c}.gcno" ]; then
      gcov -t -o "$dir/${src%.c}.o" "$src" 2>/dev/null | awk -v src="$src" '/^ *-: *0:Source:/ { on = ($0 ~ (":Source:" src "$")) } on' >> "obj/coverage/$name.parts"
    fi
  done

  #
  # Each line: "<count>:<line number>:<text>" - "-" is no code, "#####" (and "=====") not run, a count can end in '*'
  #
  awk -F: -v src="$src" '
    {
      line = $2 + 0
      if (line == 0)
        next

      count = $1
      gsub(/[ *]/, "", count)

      if (line > last)
        last = line
      if (!(line in text))
        text[line] = substr($0, length($1) + length($2) + 3)
      if (count != "-")
      {
        code[line] = 1
        if (count !~ /[#=]/)
          runs[line] += count
      }
    }
    END {
      out = "obj/coverage/'"$name"'.gcov"
      printf "" > out
      for (line = 1; line <= last; line++)
      {
        if (line in code)
        {
          ++lines
          if (runs[line] > 0)
            ++hit
        }
        printf "%9s:%5d:%s\n", (line in code) ? ((runs[line] > 0) ? runs[line] : "#####") : "-", line, text[line] >> out
      }
      printf "%6.1f %% %5d %s\n", 100 * hit / lines, lines, src
    }' "obj/coverage/$name.parts"
done | awk '{ print; hit += $1 * $3 / 100; all += $3 } END { printf "%6.1f %% %5d all\n", 100 * hit / all, all }'
