# Releasing

Passport (the v1 `Immutable` plugin) and Audience (`Plugins/ImmutableAudience`) are released separately. One
release makes a version for one plugin, and its notes list only that plugin's pull requests. Only members of the
GitHub teams `ped-stream-sdk-integrations-list` and `ped-engineering-blockchain-list` can start
"Update SDK version" or a real "Audience release" (not a dry run). A version pull request needs the usual review.

## Release one plugin

1. Actions, "Update SDK version", run on `main`, pick `package` (`passport` or `audience`) and patch or minor.
2. It opens a version pull request: Passport bumps `ENGINE_SDK_VERSION` (label `release`), Audience bumps `VersionName`
   in `ImmutableAudience.uplugin` (label `audience-release`). A bot cannot start checks: close and reopen it.
3. Merge it. Passport: `tag.yml` tags `vX.Y.Z`, `release.yml` publishes. Audience: `audience-release.yml` tags the
   merge commit `audience/vX.Y.Z` and publishes the zip. To release both, do this once per package.

Dry run: run "Audience release" on any branch with `dry_run` on (the default). It builds the zip, prints the notes in
the job summary and writes no tag and no release. A label added after the merge starts nothing: run it on `main` with
`dry_run` off before anything else merges.

Before a real release, run "Unreal Audience zip test" by hand (Actions tab): it tests the zip on Windows and Mac.

## First Audience release (0.1.0)

`VersionName` is 0.1.0 with no tag, so "Update SDK version" refuses `audience` until one exists. Run "Audience
release" on `main` with `dry_run` off: it tags the tip of `main` `audience/v0.1.0` and publishes the zip. Before it:

- Confirm the wire values (`Constants.h` still has pending notes).
- Label older Audience pull requests by hand (kind, plus `audience-only` if no v1 file changed), or Passport lists them.

## Labels

| Label | Meaning |
|---|---|
| `release` | Passport version pull request. Starts `tag.yml`. |
| `audience-release` | Audience version pull request. Starts `audience-release.yml` only. |
| `audience-feature`, `-fix`, `-performance`, `-docs`, `-chore` | Set on merge when a pull request changes `Plugins/ImmutableAudience/`, from its title prefix (`feat:`, `fix:`, and so on, after any ticket ID), else its branch prefix. |
| `ignore` | Left out of the notes. Set on merge for `ci:`, `build:`, `test:`, `refactor:` and `style:` titles, unless a v1 file changed or the title has `!` (then `audience-chore`). |
| `audience-only` | Set too when no v1 file changed. Passport notes skip it. |

A v1 file is anything outside `Plugins/`, `Samples/`, `Tests/`, `.github/` and a few root files (see
`release-logic.sh`), so a pull request that changes both plugins has no `audience-only` and is in both notes.
Audience is never Latest, and is a prerelease while `IsBetaVersion` is true. A first use creates a missing label.
