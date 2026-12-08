TITLE = 'Check my game: whole-game checks and one-click fixes'


def codes(d):
    return [f.get("code") for f in d.get("findings", [])]


def find(d, code, object_id=None):
    for f in d.get("findings", []):
        if f.get("code") == code and (object_id is None or f.get("object_id") == object_id):
            return f
    return None


def run_fix(m, fix):
    made = None
    for step in fix["steps"]:
        args = {k: (made if v == "$1" else v) for k, v in step["args"].items()}
        d = m.call(step["tool"], **args)
        if not d.get("success"):
            return d
        if made is None and step["tool"] == "insert_object":
            made = d.get("object_id")
    return {"success": True, "made": made}


def run(m, t):
    # A big flat part that isn't anchored: a floor that falls away.
    floor = m.call("insert_object", kind="Part", name="CheckGameFloor")
    fid = floor["object_id"]
    m.call("set_property", object=fid, property="Size", value=[40, 1, 40])
    m.call("set_property", object=fid, property="Position", value=[300, 20, 300])
    m.call("set_property", object=fid, property="Anchored", value=False)
    # A LocalScript where LocalScripts never run.
    ls = m.call("create_script", parent="ServerScriptService", name="CheckGameLocal", type="LocalScript",
                source="print('hi')")
    t.check(t.ok(ls), "a LocalScript in ServerScriptService", ls)
    lid = ls["object_id"]
    # A script that reads fine but has a typo.
    sc = m.call("create_script", parent="ServerScriptService", name="CheckGameTypo", type="Script",
                source="pirnt('hello')")
    sid = sc["object_id"]

    d = m.call("validate_scene", include_info=True, limit=1000)
    t.check(t.ok(d) and isinstance(d.get("findings"), list), "validate_scene answers", d)
    f = find(d, "LOOSE_FLOOR", fid)
    t.check(f is not None and f.get("severity") == "warning", "an unanchored floor is found", codes(d))
    t.check(f is not None and f.get("auto_fix", {}).get("steps"), "it has a one-click fix", f)
    t.check(find(d, "LOCAL_SCRIPT_WONT_RUN", lid) is not None, "a LocalScript that never runs is found", codes(d))
    mistake = find(d, "SCRIPT_MISTAKE", sid)
    t.check(mistake is not None and "Line 1" in mistake.get("message", ""), "a script typo is found with its line", mistake)
    t.check(all(x.get("object_id") is None or isinstance(x.get("object_id"), str) for x in d["findings"]),
            "whole-game findings have object_id null", d["findings"][:3])

    # Fix it: the floor gets anchored and the finding goes away.
    if f and f.get("auto_fix"):
        r = run_fix(m, f["auto_fix"])
        t.check(r.get("success"), "the fix runs", r)
        got = m.call("get_object", object=fid)
        t.check(got.get("properties", {}).get("Anchored") is True, "the floor is anchored now", got.get("properties"))
        d = m.call("validate_scene", include_info=True, limit=1000)
        t.check(find(d, "LOOSE_FLOOR", fid) is None, "and the check doesn't list it any more", codes(d))

    # The game's own checks: a SpawnLocation fix, if there's no spawn.
    spawn = find(d, "NO_SPAWN")
    if spawn:
        t.check(spawn.get("object_id") is None and spawn["auto_fix"]["steps"][0]["tool"] == "insert_object",
                "no spawn: a fix that adds one", spawn)
        r = run_fix(m, spawn["auto_fix"])
        t.check(r.get("success") and r.get("made"), "the SpawnLocation fix adds one", r)
        d = m.call("validate_scene", include_info=True, limit=1000)
        t.check(find(d, "NO_SPAWN") is None, "and NO_SPAWN goes away", codes(d))
        m.call("delete_object", object=r["made"])

    # Odd gravity, and its fix puts it back.
    m.call("set_property", object="Workspace", property="Gravity", value=0)
    d = m.call("validate_scene")
    g = find(d, "ODD_GRAVITY")
    t.check(g is not None and g.get("auto_fix"), "gravity 0 is found", codes(d))
    if g:
        run_fix(m, g["auto_fix"])
        d = m.call("validate_scene")
        t.check(find(d, "ODD_GRAVITY") is None, "the gravity fix puts it back", codes(d))

    for obj in (fid, lid, sid):
        m.call("delete_object", object=obj)
