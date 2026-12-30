#!/bin/sh
cd "$(dirname "$0")" || exit 1
gcc -O2 -Wall -Wextra -o whack server.c && ./whack
