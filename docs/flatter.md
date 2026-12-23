# Flatter (Flatpak CI & Pages Repo)

Dolphin-Extra uses [`andyholmes/flatter`](https://github.com/andyholmes/flatter) in [`.github/workflows/flatpak.yml`](../.github/workflows/flatpak.yml) to build Flatpak bundles and publish an OSTree Flatpak repository to GitHub Pages.

## Triggers

- **`workflow_call`**: Invoked by [`.github/workflows/Build.yml`](../.github/workflows/Build.yml) during regular sync/release runs ([`.github/workflows/Sync.yml`](../.github/workflows/Sync.yml)).
- **`schedule`**: Runs daily at `00:00 UTC`.
- **`workflow_dispatch`**: Manual trigger from GitHub Actions.

## Build Matrix

| Matrix `arch` | Flatpak `build_arch` | Runner | Extra flags |
| --- | --- | --- | --- |
| `x86_64` | `x86_64` | `ubuntu-24.04` | None (baseline) |
| `x86_64-v3` | `x86_64` | `ubuntu-24.04` | `-march=x86-64-v3` |
| `aarch64` | `aarch64` | `ubuntu-24.04-arm` | None |

- `max-parallel: 1` is set so matrix jobs run sequentially without racing on shared Flatter state.
- `cache-key: ${{ matrix.arch }}` isolates `x86_64-v3` from `x86_64` so the `x86-64-v3` build does not overwrite the baseline `x86_64` branch in the OSTree cache.
- `upload-pages-artifact: ${{ matrix.arch == 'aarch64' }}` ensures only the final matrix job uploads the `github-pages` artifact for the `deploy` job.

## Bundles & Releases

Each matrix job exports a signed (when `GPG_PRIVATE_KEY` / `GPG_PASSPHRASE` secrets are available to the repository owner) `.flatpak` bundle named `org.DolphinEmu.dolphin-emu-<arch>.flatpak` and uploads it as `flatpak-<arch>-build`.

[`.github/workflows/Release.yml`](../.github/workflows/Release.yml) downloads all `*-build` artifacts, so all three Flatpak bundles (`x86_64`, `x86_64-v3`, `aarch64`) are automatically attached to GitHub Releases.
