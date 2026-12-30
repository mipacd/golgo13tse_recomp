# Repository contents

`source-files.json` is the shared allowlist for Git and source ZIPs. The repository
contains project code and tests, CMake configuration, shaders, licenses, CI,
the player README and screenshots, maintained build/status documentation, and
the tools needed to build, package, validate, or create local test fixtures.

Research notes, decompilation reference Markdown, inventories, historical reports,
retired build scripts and one-off inspection/comparison scripts remain on disk
but are ignored. ROMs, patches, extracted assets, save states, build output, SDKs
and downloaded dependencies also stay local. No local reference files are deleted
by this policy.

Code files are allowed within the named source trees. Documentation and scripts
use explicit filenames, so a newly created research note or Python utility does
not accidentally become part of the repository. Required Python tools include
the standalone console builder, packaging/CI checks, palette generation, and the
annotated capture exporter with its two reader dependencies. Python is not needed
to run the desktop game.

## Adding a maintained file

Add its path to `files` in `source-files.json`, or use an existing code-tree rule.
Then regenerate and verify the ignore rules:

```sh
python3 tools/source_policy.py --write-ignore
python3 tools/test_source_policy.py
python3 tools/source_policy.py --require-git
python3 tools/package_desktop_source.py
```

The generator does not change the Git index. CI rejects tracked files outside the
allowlist, including files added with `git add -f`. Ignore rules do not remove
files from an existing index or rewrite earlier commits. To stop tracking a file
in another checkout, use `git rm --cached -- path/to/file`; the local file remains.

## Build documentation

- [Desktop build and test instructions](desktop-builds.md)
- [Dependency downloads and offline builds](dependencies.md)
- [Experimental Dreamcast build](dreamcast-builds.md)
- [PS Vita testing build](vita-builds.md)
- [Release status](release-todo.md)
- [Desktop validation](desktop-validation.md)

The Dreamcast build remains available for development; it is not an accepted
release. Historical hardware reports remain in the local reference files.
