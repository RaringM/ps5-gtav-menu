# Building from source

Release ZIPs are built by the same commands this page describes. You only need this page to build
the menu yourself, to inject it from a PC instead of a package, or to work on the code. Linux is the
tested build host.

## PS5 packages

Install **make**, **Python 3.11+**, **LLVM 20** (Clang, LLD and `llvm-config`) and the
**PS5 payload SDK**. `tools/ci/toolchains.env` pins their exact versions and hashes, and on
Debian or Ubuntu `tools/ci/install-llvm.sh` and `tools/ci/install-ps5-sdk.sh [DIR]` install them. The
SDK is a source commit, because no released SDK starts on the newest firmware; the script builds it
with LLVM 20 (on other systems, set `LLVM_CONFIG` for it too). Then select the SDK and the toolchain explicitly:

```sh
export PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk
export LLVM_CONFIG=/usr/bin/llvm-config-20
make package-universal
```

The universal ELFs are written under `build/ps5/universal/production/` and the three packages
(standalone, OnionHEN, etaHEN) under `build/pkg/universal/`. To build one delivery only, add
`UNIVERSAL_DELIVERIES=standalone` (or `onionhen` / `etahen`). Building never deploys anything to
the console.

Exact-target builds are also available: `make GTAV_TARGET=ppsa04263-01.010.002 all` builds the EU
loader and worker for that game version only. The default target is `ppsa04264-01.010.002`; target names are the lowercase title ID and game version
from the README's table (`ppsa04264-01.011.001`, `ppsa04264-01.005.000`, ...).

The included container installs the same pinned toolchains (LLVM 20, the PS5 SDK and OpenOrbis):

```sh
podman build -t gtav-menu-builder .
podman run --rm --userns=keep-id -v "$PWD:/workspace:Z" gtav-menu-builder package-universal ps4-plugin-release-all
```

`make help` lists the other targets.

## PS4 plugin

The PS4 plugin builds with clang and ld.lld from LLVM 20 and the OpenOrbis PS4 toolchain
**v0.5.4** (`toolchain-llvm-18.tar.gz`; `tools/ci/install-openorbis.sh [DIR]` downloads and checks it):

```sh
make ps4-plugin-release OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
```

The package lands in `build/pkg/cusa00411-01.57/ps4-plugin/` with `validation.json` and
`package-manifest.json` (hashes, source commit, boot-pool mode). The PRX bytes do not depend on
where the checkout or the toolchain is installed. `validation.json` also records the toolchain:
the compiler and linker lines left in the ELF, and the SHA-256 of the OpenOrbis files that shape the
PRX (`link.x`, the `libkernel` and `libSceLibcInternal` stubs, `create-fself` and the headers), with
`pinned` true when they are the v0.5.4 release's. `tools/release.py` ships a PRX only when the pinned
OpenOrbis files and LLVM 20 built it. The plugin links only the console's libc and kernel stubs.

## Release assets

`tools/release.py` assembles and checks a release from the built packages:

```sh
GTAV_RELEASE_VERSION=vX.Y.Z make package-universal
make ps4-plugin-release-all OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
python3 tools/release.py assemble --tag vX.Y.Z
python3 tools/release.py verify --tag vX.Y.Z
```

`GTAV_RELEASE_VERSION` stamps the loader with that version instead of the tag or commit at `HEAD`,
so a build made and tested before the tag exists is the build that ships. It must be a `v*` tag
name, and a checkout with uncommitted changes to tracked files is refused; the release workflows set
it to the tag.

Run `assemble` with the tag checked out. It writes the ZIPs, `release-manifest.json` and
`SHA256SUMS` listed in the README to `build/release/`. `make ps4-plugin-release-all` builds the PS4
plugin for every game version a release ships, and `GTAVMenu-PS4-plugin.zip` holds them, one folder
each. `assemble`, `verify` and `publish` refuse a release without that ZIP unless `--no-ps4-plugin`
is given, which `release-manifest.json` records as `"ps4Plugin": null`. Pushing a `v*` tag runs the
same steps in the Forgejo and GitHub release workflows, which keep the result as a workflow artifact
for 14 days; they do not publish a release.

`python3 tools/release.py publish --platform forgejo|github --tag vX.Y.Z --assets DIR` publishes a
verified asset folder (it reads `FORGEJO_TOKEN` or `GITHUB_TOKEN`). Before its first API call it
checks that the tag is on that platform's git remote at the commit the assets were built from
(`--remote`; `origin` for Forgejo and `github` for GitHub by default), and it refuses a tag that
already has a release. The release text names the games and adds the highlights from the annotated
tag's message body, or from `--notes FILE`; with neither it refuses, unless `--no-notes` is given.
The release stays a draft until every file is uploaded, and a failed run deletes its draft.

## Injecting from a PC

A PC can inject the menu it built instead of using a package. This needs **curl**, **socat**, and
the console's FTP, ps5debug and payload services (default ports 2121, 744 and 9021). Set the target
and the console's address, start GTA, wait until you control your character in Story Mode, then:

```sh
export GTAV_TARGET=ppsa04264-01.010.002  # ppsa04263-01.010.002 for EU, ppsa04264-01.011.001
export PS5_HOST=<console-ip>
./menu-ctl.sh cave-inject
./menu-ctl.sh doctor
```

To start the loader **before** launching GTA, run `./menu-ctl.sh watch` instead; add `--persist` to
inject after every relaunch, and `./menu-ctl.sh daemon-stop` stops that watcher. On 01.011.001,
`watch` also grows the game's tables at launch; `--no-boot-pools` keeps the stock tables.

The loader checks the exact game build and verifies its writes. After a failed or interrupted
injection, restart GTA before trying again. For a health check of an installed universal package,
use `GTAV_AUTO_TARGET=1 ./menu-ctl.sh doctor`. `./menu-ctl.sh help` lists every host command; the
[tools index](tools.md) says which script each one runs.
