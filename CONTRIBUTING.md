# Contributing to SplatQuest

Thank you for helping. Bug reports, tests on headsets and code are all welcome. Please follow the [Code of Conduct](CODE_OF_CONDUCT.md).

## Reporting a bug

[Open an issue](https://github.com/cpstest-tech/SplatQuest/issues/new/choose) with:

- your headset (Quest 3 or 3S) and Horizon OS version, and your computer's operating system;
- the SplatQuest version (shown in the launcher) and what you did;
- the logs: see [Collecting logs](docs/TROUBLESHOOTING.md#collecting-logs).

Never attach game files, dumps, saves, `online_identity.ini`, generated code, or screenshots and videos that show the game's content.

## Contributing code

1. Read the [development guide](docs/DEVELOPMENT.md) and the [architecture](docs/ARCHITECTURE.md).
2. Keep each pull request to one change, and explain what it fixes and how you checked it.
3. Run the tests that cover your change (Go tests for the Builder, `ctest` for the runtime). Add tests for major changes.

Rules for the code (also in [AGENTS.md](AGENTS.md)):

- **Formatting.** C and C++ follow `.clang-format` (`scripts/install-hooks.sh` installs a pre-commit hook that formats staged files). Go follows `gofmt`.
- **Clean, straightforward code.** Prefer clear code over micro-optimisations the compiler already does. Comment just enough to understand how it works. Keep the code modular.
- **Logging.** Use the project's logger (`RBREW_LOG_*` in C++); no `std::cout` or `printf` for messages.
- **Game changes** go in a manifest patch (`Manifest/`) or in `recompiler/port/hooks/`, never in generated code.
- **Performance changes** are measured on a headset with the method in the [performance log](docs/perf-log.md): before and after, same scene, same settings. Record the result there, including changes that did not help.
- **No Nintendo material.** No game code, assets, generated code, keys or copied artwork. Original or freely licensed work only, with its licence in `LICENSES/`.

By contributing you agree that your contribution is licensed under the [Mozilla Public License 2.0](LICENSE.txt).
