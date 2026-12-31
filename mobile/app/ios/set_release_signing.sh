#!/usr/bin/env bash
# Copyright (c) 2026-present The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
#
# Sets manual signing on the app for a store build:
#
#   ios/set_release_signing.sh <team id> <provisioning profile name>
#
# Used by the "Mobile wallet" workflow on its build machine. It adds the
# settings to Flutter/Release.xcconfig, which only the app itself reads, so
# the libraries built beside it are left alone. Do not commit the result: the
# project in the repository carries no signing identity.

export LC_ALL=C
set -euo pipefail

if [ "$#" -ne 2 ] || [ -z "$1" ] || [ -z "$2" ]; then
  echo "usage: $0 <team id> <provisioning profile name>" >&2
  exit 1
fi

CONFIG="$(cd "$(dirname "$0")" && pwd)/Flutter/Release.xcconfig"
{
  echo
  echo "// Added by set_release_signing.sh for this build only."
  echo "DEVELOPMENT_TEAM = $1"
  echo "CODE_SIGN_STYLE = Manual"
  echo "CODE_SIGN_IDENTITY = Apple Distribution"
  echo "CODE_SIGN_IDENTITY[sdk=iphoneos*] = Apple Distribution"
  echo "PROVISIONING_PROFILE_SPECIFIER = $2"
} >> "$CONFIG"
echo "The app is set to sign for team $1 with profile \"$2\"."
