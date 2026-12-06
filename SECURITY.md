# Security

## Reporting a problem

Please do not report security problems in public issues or discussions.

Report them privately through [GitHub's private vulnerability reporting](https://github.com/HunterBowTen/ps3-pkg-manager/security/advisories/new). Describe the problem, how to reproduce it, and which version and platform (PS3 firmware or RPCS3) you used. You will get an answer as soon as possible, and a fix is released as a new version.

## Supported versions

Only the [latest release](https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest) gets fixes. PKG Manager offers new versions in **Settings > Software update**.

## What counts

For example: a list or a server that can make PKG Manager write outside its folders, crash in a way that can be controlled, or leak key material or account files; a way around the HTTPS certificate checks; or a package that is installed without the checks the app promises (size, SHA-256, title ID).

PKG Manager never ships keys, list addresses or content, and never logs key material. If you find any of these in the repository or a release, please report it privately too.
