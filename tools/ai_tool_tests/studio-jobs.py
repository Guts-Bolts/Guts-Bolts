TITLE = "Studio jobs: script search/replace, copy/move/group, attributes, screen effects, Library"


def run(m, t):
    # --- search_scripts / replace_in_scripts
    a = m.call("create_script", parent="ServerScriptService", name="JobsScriptA", type="Script",
               source="local JobsCoins = 0\nprint('JobsCoins', JobsCoins)\n")
    b = m.call("create_script", parent="ServerScriptService", name="JobsScriptB", type="Script",
               source="-- nothing about it here\nlocal JobsCoinsMax = 10\n")
    t.check(t.ok(a) and t.ok(b), "two scripts made", [a, b])
    d = m.call("search_scripts", text="JobsCoins")
    t.check(t.ok(d) and d.get("total_matches") == 4, "search finds every use", d)
    lines = sorted((x["script"], x["line"]) for x in d.get("matches", []))
    t.check(("JobsScriptA", 1) in lines and ("JobsScriptB", 2) in lines, "with script names and line numbers", lines)
    d = m.call("search_scripts", text="JobsCoins", whole_word=True)
    t.check(t.ok(d) and d.get("total_matches") == 3, "whole_word skips JobsCoinsMax", d)
    d = m.call("search_scripts", text="nothing-like-this-anywhere")
    t.check(t.ok(d) and d.get("total_matches") == 0 and d.get("note"), "no match says so", d)

    p = m.call("replace_in_scripts", find="JobsCoins", replace="JobsGems", whole_word=True)
    t.check(t.ok(p) and p.get("applied") is False and p.get("total_replacements") == 3, "replace previews first", p)
    src = m.call("read_script", object=a["object_id"]).get("source", "")
    t.check("JobsGems" not in src, "the preview changed nothing", src)
    p = m.call("replace_in_scripts", find="JobsCoins", replace="JobsGems", whole_word=True, apply=True)
    t.check(t.ok(p) and p.get("applied") is True, "replace applies", p)
    src = m.call("read_script", object=a["object_id"]).get("source", "")
    t.check("local JobsGems = 0" in src and "print('JobsCoins', JobsGems)" not in src, "script A changed", src)
    srcb = m.call("read_script", object=b["object_id"]).get("source", "")
    t.check("JobsCoinsMax" in srcb, "whole_word left JobsCoinsMax alone", srcb)

    # --- duplicate_object / move_object / group_objects
    part = m.call("insert_object", kind="Part", name="JobsPost")
    pid = part["object_id"]
    m.call("set_property", object=pid, property="Position", value=[500, 10, 500])
    m.call("set_property", object=pid, property="Anchored", value=True)
    d = m.call("duplicate_object", object=pid, count=3, offset=[6, 0, 0])
    copies = d.get("copies", [])
    t.check(t.ok(d) and len(copies) == 3, "three copies made", d)
    if copies:
        last = m.call("get_object", object=copies[-1]["object_id"])
        pos = last.get("properties", {}).get("Position")
        t.check(pos and abs(pos[0] - 518) < 0.01 and abs(pos[1] - 10) < 0.01, "copies make a row 6 studs apart", pos)

    g = m.call("group_objects", objects=[pid] + [c["object_id"] for c in copies], name="JobsFence")
    t.check(t.ok(g) and len(g.get("objects", [])) == 4, "grouped into a Model", g)
    gid = g.get("object_id")
    mv = m.call("move_object", object=gid, move_by=[0, 5, 0])
    t.check(t.ok(mv), "move a whole model", mv)
    first = m.call("get_object", object=pid).get("properties", {}).get("Position")
    t.check(first and abs(first[1] - 15) < 0.01, "every part in it moved up 5", first)
    mv = m.call("move_object", object=gid, rotate_by=[0, 90, 0])
    t.check(t.ok(mv), "turn a whole model", mv)
    mv = m.call("move_object", object=gid)
    t.check(t.code(mv) == "INVALID_INPUT", "nothing to do is an error", mv)
    folder = m.call("insert_object", kind="Folder", name="JobsStorage", parent="ServerStorage")
    if t.ok(folder):
        mv = m.call("move_object", object=gid, parent=folder["object_id"])
        t.check(t.ok(mv) and mv.get("parent", {}).get("object_id") == folder["object_id"], "move into another parent", mv)
    ug = m.call("group_objects", action="ungroup", object=gid)
    t.check(t.ok(ug) and len(ug.get("objects", [])) == 4, "ungroup gives the parts back", ug)
    t.check(t.code(m.call("get_object", object=gid)) == "OBJECT_NOT_FOUND", "the empty group is gone", gid)

    # --- attributes_and_tags
    d = m.call("attributes_and_tags", object=pid, action="set", name="Damage", value=25)
    t.check(t.ok(d) and d.get("attributes", {}).get("Damage") == 25, "set a number attribute", d)
    d = m.call("attributes_and_tags", object=pid, action="set", name="Glow", value=[255, 0, 0], type="Color3")
    t.check(t.ok(d) and d.get("attributes", {}).get("Glow", {}).get("Color3") == [1, 0, 0], "set a colour attribute", d)
    d = m.call("attributes_and_tags", object=pid, action="add_tag", name="JobsLava")
    t.check(t.ok(d) and "JobsLava" in d.get("tags", []), "add a tag", d)
    r = m.call("run_lua", code="print(#game:GetService('CollectionService'):GetTagged('JobsLava'), "
                               "workspace:FindFirstChild('JobsPost', true):GetAttribute('Damage'))")
    out = " ".join(r.get("output", r.get("lines", [])) if isinstance(r.get("output", r.get("lines")), list) else [str(r)])
    t.check("1" in out and "25" in out, "scripts see the tag and attribute", r)
    d = m.call("attributes_and_tags", object=pid, action="remove_tag", name="JobsLava")
    t.check(t.ok(d) and "JobsLava" not in d.get("tags", []), "remove a tag", d)
    d = m.call("attributes_and_tags", object=pid, action="remove", name="Nope")
    t.check(t.code(d) == "NOT_FOUND", "removing a missing attribute says so", d)

    # --- lighting_effects
    d = m.call("lighting_effects", action="add", effect="Bloom", properties={"Intensity": 0.7})
    t.check(t.ok(d) and d.get("class") == "BloomEffect", "add bloom (short name works)", d)
    t.check(abs(d.get("properties", {}).get("Intensity", 0) - 0.7) < 0.01, "with its setting", d.get("properties"))
    d = m.call("lighting_effects", action="look", look="black_and_white")
    names = [e.get("class") for e in d.get("effects", [])]
    t.check(t.ok(d) and "ColorCorrectionEffect" in names and "BloomEffect" not in names, "a look replaces the effects", names)
    cc = [e for e in d.get("effects", []) if e.get("class") == "ColorCorrectionEffect"]
    t.check(cc and abs(cc[0].get("properties", {}).get("Saturation", 0) + 1) < 0.01, "black and white = no saturation", cc)
    d = m.call("lighting_effects", action="add", effect="Sky")
    t.check(t.ok(d) and d.get("class") == "Sky", "add a Sky", d)
    d = m.call("lighting_effects", action="list")
    t.check(t.ok(d) and len(d.get("effects", [])) >= 2, "list what's in Lighting", d)
    d = m.call("lighting_effects", action="look", look="none")
    names = [e.get("class") for e in d.get("effects", [])]
    t.check(t.ok(d) and "ColorCorrectionEffect" not in names and "Sky" in names, "look none takes effects out, keeps the sky", names)
    m.call("lighting_effects", action="remove", effect="Sky")
    d = m.call("lighting_effects", action="add", effect="Lasers")
    t.check(t.code(d) == "INVALID_INPUT", "an unknown effect lists the choices", d)

    # --- library (the test Studio isn't signed in)
    d = m.call("library", action="search", query="car")
    t.check(t.code(d) in ("NOT_SIGNED_IN", None) or t.ok(d), "library answers (signed out: says so)", d)

    # --- the capability list doesn't say no to these any more
    caps = m.call("get_engine_info", topic="capabilities")
    text = str(caps)
    t.check("post_processing" in text and "objects inside Lighting" not in text, "capabilities list screen effects", text[:300])
