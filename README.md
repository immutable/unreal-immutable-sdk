<div align="center">
  <p align="center">
    <a  href="https://docs.x.immutable.com/docs">
      <img src="https://cdn.dribbble.com/users/1299339/screenshots/7133657/media/837237d447d36581ebd59ec36d30daea.gif" width="280"/>
    </a>
  </p>
</div>

---

# Immutable SDK for Unreal Engine

# Documentation

For setup instructions and API references, see the [official documentation](https://docs.immutable.com/docs/sdks/unreal/overview).

## Repository layout (v2)

v2 replaces the single JavaScript-bridge plugin of v1 with three native plugins and no embedded browser. Install the ones you need: Audience and Auth are independent, Wallet needs Auth. v1 stays available at the last v1 release tag.

| Path | What it is |
| --- | --- |
| `Plugins/ImmutableAudience` | Audience analytics and attribution. Native C++, no embedded browser. See its [Readme](Plugins/ImmutableAudience/README.md). |
| `Plugins/ImmutableAuth` | Native Passport sign-in, no embedded browser. **Work in progress, not usable yet.** See its [Readme](Plugins/ImmutableAuth/README.md) and the [plan](docs/native-passport-scope.md). |
| `Plugins/ImmutableWallet` | Native zkEVM wallet. Needs ImmutableAuth. **Work in progress, not usable yet.** See its [Readme](Plugins/ImmutableWallet/README.md). |
| `Samples/ImmutableSample` | Empty C++ host project used to compile the plugins and run their Automation tests. |
| `Tools/passport-harness` | Manual macOS harness that runs the Passport core against the live sandbox. |
| `Tests/` | Engine-free tests for the Audience and Passport cores. See [Tests/README.md](Tests/README.md). |
| `docs/` | Design notes, [supported versions](docs/supported-versions.md) and CI runbooks. |

Installing by cloning this repository straight into a project's `Plugins/` folder no longer works,
because the plugins moved one level down. Copy `Plugins/<name>` into your project's `Plugins/`
folder, or use the release zips.

## Plugin Maintainers' Guide

### Prerequisites

- Git
- Unreal Engine installed from the Epic Games Launcher or built from the source code. Supported versions: **5.5 to 5.8** (see [docs/supported-versions.md](docs/supported-versions.md)).
- Microsoft Visual Studio. It is crucial to have a compatible version of Visual Studio installed. Please refer to the official documentation of Unreal Engine.

### Getting Started

1. Copy `Plugins/<name>` into a project's `Plugins/` folder, or open `Samples/ImmutableSample`, an empty C++ project that
   enables both plugins (link `Plugins` into it first, see its readme).
2. The engine-free cores build and test without Unreal: `sh Tests/core/run_local.sh` and `sh Tests/passport/run_local.sh`.
3. How CI works, and what is not yet automated: [docs/ci.md](docs/ci.md).

## Release Unreal Immutable SDK Plugin

The version lives in the root `VERSION` file. Run the **Update SDK version in VERSION** workflow, merge the pull request it opens (it carries the `release` label), and the tag and GitHub release follow. See https://github.com/immutable/unreal-immutable-sdk/releases
## Contributing
Thank you for your interest in contributing to our project! Here's a quick guide on how you can get started:

1. **Fork this Repository**: Fork the repository to your GitHub account by clicking the "Fork" button at the top right of the repository page.
2. **Create a Branch**: Once you've forked the repository, create a new branch in your forked repository where you'll be making your changes. Branch naming convention is enforced [according to patterns here](https://github.com/deepakputhraya/action-branch-name).
3. **Make Changes**: Make the necessary changes in your branch. Ensure that your changes are clear, well-documented, and aligned with the project's guidelines.
4. **Commit Changes**: Commit your changes with clear and descriptive messages following [commit message pattern here](https://github.com/conventional-changelog/commitlint?tab=readme-ov-file#what-is-commitlint). It follows [Conventional Commits specification](https://www.conventionalcommits.org/en/v1.0.0/#specification), which helps maintain a consistent and informative commit history. Read [here](https://www.conventionalcommits.org/en/v1.0.0/#why-use-conventional-commits) to learn more about the benefits of Conventional Commits.
5. **Create a Pull Request (PR)**: After you've made and committed your changes, create a PR against the original repository. Provide a clear description of the changes you've made in the PR.
6. **Example Contribution**: Refer to [this contribution](https://github.com/immutable/unity-immutable-sdk/pull/182) as an example.

## Getting Help

Immutable X is open to all to build on, with no approvals required. If you want to talk to us to learn more, or apply for developer grants, click below:

[Contact us](https://www.immutable.com/contact)

### Project Support

To get help from other developers, discuss ideas, and stay up-to-date on what's happening, become a part of our community on Discord.

[Join us on Discord](https://discord.gg/TkVumkJ9D6)

You can also join the conversation, connect with other projects, and ask questions in our Immutable X Discourse forum.

[Visit the blog](https://www.immutable.com/blog)

#### Still need help?

You can also apply for marketing support for your project. Or, if you need help with an issue related to what you're building with Immutable X, click below to submit an issue. Select _I have a question_ or _issue related to building on Immutable X_ as your issue type.

[Contact support](https://support.immutable.com/hc/en-us/requests/new)

## License

Immutable Unreal SDK repository is distributed under the terms of the [Apache License (Version 2.0)](LICENSE).
