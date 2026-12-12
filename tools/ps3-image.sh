#!/usr/bin/env bash

set -euo pipefail
cd "$(dirname "$0")/.."
ref="$(sed -n 's/^ARG PS3DK_REF=//p' tools/ps3-build.Dockerfile)"
inputs="$(git rev-parse HEAD:tools/ps3-build.Dockerfile HEAD:tools/ps3-portlibs)"
hash="$(printf '%s\n' "$inputs" | git hash-object --stdin | cut -c1-12)"
owner="$(printf '%s' "${GITHUB_REPOSITORY_OWNER:-hunterbowten}" | tr '[:upper:]' '[:lower:]')"
printf 'ghcr.io/%s/ps3-pkg-manager-build:%s-%s\n' "$owner" "$ref" "$hash"
