#!/bin/bash
# Build shell without make: gcc -Wall -Wextra -Werror
set -e
cd "$(dirname "$0")"
echo "Building shell..."
gcc -Wall -Wextra -Werror -std=c11 -pedantic -o shell main.c
echo "Done. Run: ./shell"
