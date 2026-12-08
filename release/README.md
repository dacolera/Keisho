# Releases and update channels

Keisho on the PS5 updates itself from one of three channels, chosen in
System > Updates. Each channel is a branch and a rolling GitHub release.

| Channel      | Branch         | Release                | What it carries                                   |
|--------------|----------------|------------------------|---------------------------------------------------|
| stable       | `stable`       | `channel-stable`       | Only what was proven on experimental              |
| experimental | `experimental` | `channel-experimental` | Features picked one by one after testing on dev   |
| dev          | `main`         | `channel-dev`          | Everything                                        |

## The path of a feature

1. Branch from `origin/stable`, so the feature can reach all three branches
   without dragging along anything stable does not have. A feature that
   builds on one that is not on stable yet branches from that feature.
2. Merge it into `main`. Release dev and test there.
3. When it has had enough testing on dev, merge the same feature branch into
   `experimental`. Release experimental.
4. When it has proven itself there, merge the same feature branch into
   `stable`. Release stable.

Each step is a decision of its own, and it is always the feature branch that
is merged: never one channel branch into a riskier or safer one to move a
feature along. The one exception is infrastructure every channel needs (the
updater itself, this tooling): it goes into `stable` and from there into the
other two.

A fix follows the same path. A fix to something only experimental has starts
from that feature's branch.

## Releasing

Accepting a pull request into `main`, `experimental` or `stable` releases
that channel: `.github/workflows/release-channel.yml` runs on a self-hosted
runner on the machine that has the PS5 toolchain and the signing key, and
calls the script below. If that machine is off, the release waits for it.
The same script releases by hand:

    release/release-ps5.sh <stable|experimental|dev> [notes]

It builds the channel's branch as it is on GitHub, in a checkout of its own,
signs the result and replaces the files of the channel's release. The head of
the script lists what it needs. `KEISHO_RELEASE_UPLOAD=0` stops before
anything is sent.

A channel's release holds three files: `PSModelX-<build>.zip`, which is the
whole installation (unpacked by hand it gives the title's folder), the
manifest that lists every file in it with its hash, and the manifest's
signature. A console downloads the zip and takes out of it the files that
differ from what it has.

The first zip release of a channel also carries each file on its own: the
builds from before the zip download them that way, and need that one release
to get to a build that reads the zip. The script sees it by the manifest
already published, and from the next release on only the three files are
there. A console that was not updated in between has to be installed again
by hand, from the zip. `KEISHO_RELEASE_LOOSE=0` or `1` forces either way.

A console on that channel finds the update the next time it checks, which it
does at each start unless that is turned off, and says so with a notice in
the frontend. Installing is always a choice made on the System page.

## What a build is called

A build is named by `git describe`: `v1.2.2-37-ga38573842b63` is the release
tagged `v1.2.2` and the 37 commits since, ending at that commit. That name is
what the splash, the System page and About show beside the channel, and what
a console compares with the channel's manifest to know whether it is current.
The manifest's `version` is the tag alone. The engine's own version number is
written to the log and nowhere else.

A new release tag therefore changes what every later build is called, on
every branch that has the tagged commit.

## The signing key

Updates are signed with the Ed25519 key at
`~/.config/keisho-release/update.key`; the consoles carry its public half
(`src/osd/update_key.inc`). The key is not in the repository and must never
be. Keep a copy somewhere safe: without it no installed Keisho accepts
another update, and the only way forward is installing a build with a new
key by hand.

`release/keisho-sign.c` creates a key, signs and verifies.
`release/publish-channel.sh` lays a channel out from an installed title
folder, for serving it from somewhere other than GitHub.
