# Crash hunting

When Studio or the Player crashes, the fastest way to find out why is a build with
**AddressSanitizer + UndefinedBehaviorSanitizer**. It stops at the first bad memory read
or write (reading past the end of a list, using something after it was deleted...) and
prints the exact file and line, even when a normal build would carry on for a while and
crash somewhere else later.

## 1. Build it (Linux or Mac, about twice as slow to run)

```sh
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DGB_SANITIZE=address,undefined -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build-asan --target GutsAndBolts GutsAndBoltsPlayer
```

(Ubuntu needs `libclang-rt-18-dev` for clang's sanitizer libraries; GCC works too.)
Never ship this build: it's only for finding bugs.

## 2. Hammer Studio

```sh
mkdir -p /tmp/asan
ASAN_OPTIONS=detect_leaks=0:log_path=/tmp/asan/studio \
UBSAN_OPTIONS=print_stacktrace=1:log_path=/tmp/asan/ub \
    python3 tools/studio_stress.py --exe build-asan/GutsAndBolts --rounds 2
```

`tools/studio_stress.py` opens an empty place and every game in `games/`, and through
Studio's AI tools does what people do a lot, many times over: playtest start and stop
(with explosions, walking and a stress test while it runs), delete everything in the
Workspace and undo it, long undo / redo runs, bulk changes, terrain, generated levels
and screenshots. It says which step Studio died on. The sanitizer's report (with the
file and line) is in `/tmp/asan/`.

`python3 tools/test_ai_tools.py --exe build-asan/GutsAndBolts` (every AI tool check) is
another good run under the sanitizers.

## 3. A crash on someone's own computer

On Windows, Studio and the Player write `crash_log.txt` next to themselves when they
crash, with the list of functions it was in. Ask for that file.
