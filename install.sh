#!/usr/bin/env bash
set -euo pipefail

GITHUB_USER="gokawsar"
REPOSITORY="https://github.com/${GITHUB_USER}/memlens.git"
RAW_BASE="https://raw.githubusercontent.com/${GITHUB_USER}/memlens/main"
TMP_DIR="/tmp/memlens-install"
SOURCE_DIR="${TMP_DIR}/source"
BIN_DIR="${HOME}/.local/bin"

mkdir -p "${TMP_DIR}"
rm -rf -- "${SOURCE_DIR}"
mkdir -p "${SOURCE_DIR}"

if command -v git >/dev/null 2>&1 && git clone --depth 1 "${REPOSITORY}" "${SOURCE_DIR}/repo"; then
    SOURCE_DIR="${SOURCE_DIR}/repo"
else
    command -v curl >/dev/null 2>&1 || { printf 'Install requires git or curl.\n' >&2; exit 1; }
    curl -fsSL "${RAW_BASE}/memlens.c" -o "${SOURCE_DIR}/memlens.c"
    curl -fsSL "${RAW_BASE}/churn.c" -o "${SOURCE_DIR}/churn.c"
fi

command -v gcc >/dev/null 2>&1 || { printf 'GCC is required to build MemLens.\n' >&2; exit 1; }
mkdir -p "${BIN_DIR}"
gcc -O2 -std=c11 -Wall -Wextra "${SOURCE_DIR}/memlens.c" -o "${BIN_DIR}/memlens"
gcc -O2 -std=c11 -Wall -Wextra "${SOURCE_DIR}/churn.c" -o "${BIN_DIR}/memlens-churn"
chmod 755 "${BIN_DIR}/memlens" "${BIN_DIR}/memlens-churn"

printf '\nMemLens installed in %s\n' "${BIN_DIR}"
case ":${PATH}:" in
    *":${BIN_DIR}:"*) printf 'Run the lab demo: memlens --demo\n' ;;
    *) printf 'Add it to PATH with: export PATH="$HOME/.local/bin:$PATH"\n'
       printf 'Run the lab demo now: %s/memlens --demo\n' "${BIN_DIR}" ;;
esac