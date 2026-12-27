# The renderer's play profile

`renderer.profdata.xz` says how often each branch of the renderer's own code (`gpu/vk`) ran while the game was played on a PS5
Pro (Longshot Trinity v0.8.99). The compiler lays the busy code out by it. It holds function names and counts of this
project's code, and nothing of the game.

`ps5/builder/build_kit.sh` uses it unless `PS5_VK_PGO` is set: `off` builds without it, `gen` makes a counting title to record a
new one (`ps5/build.py`), a path uses another. `ps5/tools/trinity_run.py --profile <patch>` does all of it: the counting title, the
recording fetched after some play, and the build made with it. A function changed since the recording is built as without a profile.
