#!/bin/bash
# A throwaway key for the update test: key.pem signs, update_test_key.h is
# what a test build (TC_TEST_UPDATES) trusts instead of the real keys.
# Usage: tests/mac_e2e/make_test_key.sh <folder>
set -euo pipefail
mkdir -p "$1"
openssl ecparam -name prime256v1 -genkey -noout -out "$1/key.pem"
{
    echo "inline constexpr unsigned char kUpdateTestKey[] = { 0x45, 0x43, 0x53, 0x31, 0x20, 0x00, 0x00, 0x00,"
    openssl ec -in "$1/key.pem" -pubout -outform DER 2> /dev/null | tail -c 64 | xxd -i
    echo "};"
} > "$1/update_test_key.h"
