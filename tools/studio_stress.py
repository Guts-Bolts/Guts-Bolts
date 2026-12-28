#!/usr/bin/env python3
"""Hammers Studio with heavy actions to find crashes (tools for engine developers).

For each game in games/ (or the ones named), starts Studio with that game open and its
MCP server on, then does the things people do a lot, many times over: playtest start /
stop (with explosions and a stress test while it runs), undo and redo in long runs,
deleting everything in the Workspace and undoing it, bulk changes, terrain, level
generation and screenshots. If Studio dies, it says which step and where its log is.

Best with a crash-hunting build, which stops at the first bad memory read or write and
prints exactly where (docs/engine/crash-hunting.md):

    cmake -B build-asan -DGB_SANITIZE=address,undefined -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build-asan --target GutsAndBolts
    ASAN_OPTIONS=detect_leaks=0:log_path=/tmp/asan/studio \\
        python3 tools/studio_stress.py --exe build-asan/GutsAndBolts [--rounds 3] [game ...]

On Linux without a screen it runs Studio under xvfb-run. Studio is pointed at a server
that doesn't exist and a throwaway account folder, so nothing is published.
"""
import argparse
import glob
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


class StudioDied(Exception):
    pass


class Mcp:
    def __init__(self, port, proc):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.next_id = 0
        self.proc = proc
        self.tally = {}

    def rpc(self, method, params=None, timeout=120):
        self.next_id += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.next_id, "method": method, "params": params or {}}).encode()
        req = urllib.request.Request(self.url, data=body, headers={"Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(req, timeout=timeout) as r:
                reply = json.loads(r.read())
        except Exception as e:
            if self.proc.poll() is not None:
                raise StudioDied(f"Studio stopped (exit code {self.proc.returncode}) during {method}") from e
            raise
        if "error" in reply:
            return {"success": False, "error": reply["error"]}
        return reply["result"]

    def call(self, tool, **args):
        res = self.rpc("tools/call", {"name": tool, "arguments": args})
        if "structuredContent" in res:
            d = res["structuredContent"]
        else:
            try:
                d = json.loads(res["content"][0]["text"])
            except Exception:
                d = res
        # (How many of each step really happened: a stress run that does nothing proves nothing.)
        done, tried = self.tally.get(tool, (0, 0))
        self.tally[tool] = (done + (1 if isinstance(d, dict) and d.get("success") is not False else 0), tried + 1)
        return d


def workspace_ids(m):
    d = m.call("get_game_tree", root="Workspace", depth=1)
    names = []
    for line in d.get("tree", "").splitlines()[1:]:
        mt = re.match(r"  (\S.*?) \((\w+)\) (#\d+)", line)
        if mt and mt.group(2) not in ("Camera", "Terrain"):
            names.append(mt.group(3))   # (by id: several things can share a name)
    return names


def hammer(m, rounds, say):
    for r in range(rounds):
        say(f"round {r + 1}: playtest start/stop with explosions and a stress test")
        for _ in range(3):
            m.call("playtest", action="start")
            time.sleep(1.5)
            m.call("playtest_input", action="hold", keys=["W"], seconds=0.5)
            m.call("spawn_explosion", position=[0, 5, 0], radius=12)
            m.call("screenshot")
            time.sleep(0.5)
            m.call("playtest", action="stop")
        m.call("stress_test", device="cheap_phone", crates=150, seconds=1)

        say(f"round {r + 1}: delete everything in the Workspace, then undo it all")
        names = workspace_ids(m)
        deleted = 0
        for n in names[:60]:
            d = m.call("delete_object", object=n)
            deleted += 1 if d.get("success") else 0
        for _ in range(deleted):
            m.call("undo")
        say(f"round {r + 1}: long undo / redo runs")
        for _ in range(40):
            m.call("undo")
        for _ in range(40):
            m.call("redo")

        say(f"round {r + 1}: bulk changes, terrain, a generated level")
        m.call("find_and_change", kind="BasePart", change={"property": "Transparency", "op": "Set to", "value": "0.3"}, apply=True)
        m.call("undo")
        m.call("terrain", action="generate", seed=r + 1, hills=0.5, size=128)
        m.call("terrain", action="fill_ball", position=[0, 0, 0], radius=8, material="Lava")
        m.call("generate_level", style="Obby", seed=r + 2, count=6, tries=4, at=[0, 300, 0])
        m.call("playtest", action="start")
        time.sleep(1.0)
        m.call("playtest", action="stop")
        for _ in range(4):
            m.call("undo")
        m.call("terrain", action="clear")
        m.call("validate_scene")


def run_game(exe, game, port, rounds, tmp):
    cfg = os.path.join(os.path.dirname(exe), "assistant.json")
    with open(cfg, "w") as f:
        json.dump({"mcp": True, "mcpPort": port}, f)
    # Deleting normally waits for a person to press Allow: not in a stress run (put back after).
    activity = os.path.join(os.path.dirname(exe), "AiActivity.json")
    kept = activity + ".stress-backup"
    if os.path.exists(activity):
        shutil.copyfile(activity, kept)
    with open(activity, "w") as f:
        json.dump({"askFirst": False, "log": []}, f)
    env = dict(os.environ, GB_SERVER="127.0.0.1:9", GB_ACCOUNT_DIR=os.path.join(tmp, "account"))
    cmd = [exe, "--open", game] if game else [exe]
    if sys.platform.startswith("linux") and not os.environ.get("DISPLAY") and shutil.which("xvfb-run"):
        cmd = ["xvfb-run", "-a", "-s", "-screen 0 1280x800x24"] + cmd
    name = os.path.basename(game) if game else "empty place"
    log_path = os.path.join(tmp, re.sub(r"[^\w.-]", "_", name) + ".log")
    log = open(log_path, "w")
    proc = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT, env=env, cwd=os.path.dirname(exe),
                            start_new_session=True)
    m = Mcp(port, proc)
    step = ["starting"]

    def say(s):
        step[0] = s
        print(f"  {name}: {s}", flush=True)

    try:
        deadline = time.time() + 180
        while True:
            try:
                m.rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                     "clientInfo": {"name": "studio_stress", "version": "1"}}, timeout=5)
                break
            except StudioDied:
                raise
            except Exception:
                if proc.poll() is not None:
                    raise StudioDied(f"Studio stopped while opening (exit code {proc.returncode})")
                if time.time() > deadline:
                    raise StudioDied("Studio's MCP server didn't come up")
                time.sleep(0.5)
        hammer(m, rounds, say)
        say("done, no crash. Steps that worked: " +
            ", ".join(f"{k} {d}/{t}" for k, (d, t) in sorted(m.tally.items())))
        return None
    except StudioDied as e:
        return f"{name}: {e} (step: {step[0]}). Log: {log_path}"
    finally:
        try:
            os.killpg(proc.pid, 15)
            proc.wait(timeout=20)
        except Exception:
            try:
                os.killpg(proc.pid, 9)
            except Exception:
                pass
        log.close()
        os.remove(cfg)
        if os.path.exists(kept):
            shutil.move(kept, activity)
        else:
            os.remove(activity)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(ROOT, "build", "GutsAndBolts"))
    ap.add_argument("--port", type=int, default=44811)
    ap.add_argument("--rounds", type=int, default=2)
    ap.add_argument("games", nargs="*", help="game files (default: an empty place and every games/*.gbscene)")
    a = ap.parse_args()
    exe = os.path.abspath(a.exe)
    if not os.path.exists(exe):
        sys.exit(f"No Studio at {exe}: build it first.")
    games = [os.path.abspath(g) for g in a.games] or [""] + sorted(glob.glob(os.path.join(ROOT, "games", "*.gbscene")))
    tmp = tempfile.mkdtemp(prefix="gb-studio-stress-")
    crashes = []
    for g in games:
        err = run_game(exe, g, a.port, a.rounds, tmp)
        if err:
            print("  CRASH " + err, flush=True)
            crashes.append(err)
    print(f"\n{len(games) - len(crashes)}/{len(games)} games without a crash (logs in {tmp})")
    sys.exit(1 if crashes else 0)


if __name__ == "__main__":
    main()
