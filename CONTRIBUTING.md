# Contributing

Issues and pull requests are welcome, in Thai or English.

1. Open an issue first for anything larger than a small fix.
2. Build both variants before you send a pull request:
   `firmware/scripts/build_tesaiot.sh --sysbuild` and the same with `--kit`.
3. Say what you tested, and on which board. "Build only" is a fine answer; just
   say so.
4. Give every new source file an SPDX license line (Apache-2.0).
5. Add only images, fonts and binaries whose license allows redistribution, and
   list them in `NOTICE`.
6. Never commit WiFi passwords, keys, certificates or device identifiers.

Commit messages use `<type>(<scope>): <subject>`, for example
`fix(display): keep the backlight on after a warm reset`.

Contributions are accepted under the Apache License 2.0.

For a security problem, use GitHub's private vulnerability reporting on this
repository instead of a public issue.
