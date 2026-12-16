# Contributing

PRs are welcome, and most of them here are written with coding agents. This page is for you and your agent; [AGENTS.md](AGENTS.md) holds the rules for the code itself.

## Start from the vision

The [README](README.md) intro and roadmap decide what gets merged: a kaleidoscope and instrument for iPhone Duo where the fold drives the picture and the sound together. Work outside it is declined however well it's built: a feature that doesn't use the hinge, a sequencer, an export pipeline, tooling for one person's workflow. If you're unsure whether an idea fits, open an issue or a draft PR and ask before you build much.

Solve one problem per PR. Split unrelated fixes, and leave drive-by refactors for their own PR.

## Use a strong model, and review the work

- Use the most capable model you have, with reasoning effort to match the work's complexity and risk.
- Before you open the PR, have a fresh agent review the diff and fix what it finds (or say in the PR why you didn't). A reviewer from a different model family tends to catch more; we recommend one but don't require it.
- Follow [AGENTS.md](AGENTS.md): the audio thread rules, the portable core, the shared tuning, and the checks to run for the files you touched.

## Show the change works

Put the evidence in the PR, not in git.

- **Sound**: before/after recordings of the same gesture on the phone, and say what you hear change. Recordings from the speaker and from headphones can differ, so say which.
- **Picture**: before/after screenshots or renders from `python3 tools/shader_preview.py`, including a non-integer k; a short screen recording when motion or timing matters.
- **Bug fix**: the reproduction, kept as a test in `core/tests/core_tests.cpp` that fails before the fix and passes after, where the bug lives in the core.
- **Device**: the items from the README's on-device checklists you ran on an iPhone Duo, and in which postures.
- Say what you couldn't check, such as anything you only saw in the simulator.

## Write the PR top-down

Someone who reads only the first screen should know what changed, why, how you know it works, and what could break. Details go below. Use the sections in the [PR template](.github/pull_request_template.md), and keep prose short.

- **Title**: the area and what changed, in searchable words, for example `Strings: bowing keeps sounding after the finger lifts`.
- **Summary**: two to four sentences. Add a small visual if it makes the point faster: a screenshot, a shader preview, a diff of a file tree.
- **Evidence**: before and after, as above.
- **Risk**: is this easy to undo (a two-way door) or hard to undo (one-way: saved settings, the uniform layout, a vendored port)? What else could it break: the audio thread, the feel, phones that aren't a Duo, accessibility?
- **Details**: design choices, what you ruled out, the checks you ran with their numbers.
- **Attribution**, last line: the model and harness that wrote the code, and the reviewer's model if you used one, for example `Written by Claude Opus 5.5 in Claude Code; reviewed by GPT-5 in Codex.` Write `No agent` if you wrote it yourself. Commit messages carry no co-author or attribution lines.

## Nothing copyrighted

No copyrighted audio, samples or scores in git, and nothing derived from them. Third-party code follows the rules in [AGENTS.md](AGENTS.md#third-party-code). Contributions are under the [MIT license](LICENSE).

---

Adapted from the [contributing guide](https://github.com/jamesondh/chimera-vocal-synth/blob/main/CONTRIBUTING.md) of Chimera Vocal Synth (MIT).
