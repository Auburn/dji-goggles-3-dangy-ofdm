# Installing OpenOFDM

You need DJI Goggles 3 with firmware `01.00.1600`, a USB cable, git, [Node.js](https://nodejs.org) 24 or newer, pnpm, adb and the Android NDK (r25 or newer). If the NDK is not in Android Studio's own folder, say where it is: `export ANDROID_NDK_HOME=<the NDK's folder>`.

> [!WARNING]
> Read tinkerglass' [safety notes](https://github.com/tinkerglass-org/tinkerglass/blob/main/docs/safety.md) first. You do this at your own risk.

## Build it and try it

```sh
git clone https://github.com/tinkerglass-org/tinkerglass
cd tinkerglass
git clone https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm mods-external/open_ofdm
pnpm install
./tg dev build --only=open_ofdm
```

The folder `mods-external` is newer than tinkerglass 0.4.0: with that version (`git clone --branch v0.4.0 …`) use `mods/open_ofdm` instead.

Then connect the goggles by USB:

```sh
./tg dev push open_ofdm
```

With tinkerglass 0.4.0 add `--experimental`. If the goggles already have mods, a newer tinkerglass refuses this until it has shown what will change: run `./tg dev push open_ofdm --preview`, read it, then run it again with the `--confirm=…` it prints in place of `--preview`. This only loads the mod into memory: a restart of the goggles removes it.

## Install a release

A release is the file `tinkerglass-mod.zip`. It needs a tinkerglass newer than 0.4.0; 0.4.0 has no command or page that installs such files. The mod is not attested by tinkerglass' maintainers, so the web app shows it only with **Developer mode → Show and install untrusted mods**, and `./tg mod plan` and `./tg mod apply` want `--allow-untrusted`.

On the command line, in the tinkerglass folder: `plan` only shows what will change, `apply` asks first, and with `--temporary` a restart removes the mod again.

```sh
./tg dev build --core-only     # prints the name of the platform's zip
./tg mod plan --bundle=out/<that zip> --temporary --allow-untrusted ./tinkerglass-mod.zip
./tg mod apply --bundle=out/<that zip> --temporary --allow-untrusted ./tinkerglass-mod.zip
```

Check who built the file before you install it:

```sh
gh attestation verify tinkerglass-mod.zip --repo fpvdangy/dji-goggles-3-dangy-ofdm \
  --signer-workflow tinkerglass-org/tinkerglass/.github/workflows/mod-release.yml
```

## Make a release

1. Add the topic `tinkerglass-mod` in the repository's **About** settings. Without it tinkerglass refuses the repository.
2. Set `version` in `mod.json` to a plain version such as `0.2.0` (no `-rc1` or `-test`), and commit.
3. Build the file and try it: `tools/pack.sh` writes `dist/tinkerglass-mod.zip`.
4. Push the tag `v0.2.0`, the same version with a `v`. GitHub then builds the file itself, signs where it came from, publishes the release and tells tinkerglass' catalog.

The signature is made on GitHub with the repository's own identity; there is no key to keep. `tools/pack.sh` gives the same bytes each time with the same commit and the same NDK. GitHub's file differs if its NDK is another version. The tinkerglass commit in `.github/workflows/ci.yml` sets the SDK of the release: a tinkerglass with an older SDK than that refuses the file, so choose the oldest commit that works.
