TITLE = 'Roblox-style ragdolls: the docs explain switching Motor6Ds off'


def run(m, t):
    d = m.call("get_engine_info", topic="concepts")
    text = d.get("text", "") if t.ok(d) else ""
    for word in ("RAGDOLLS", "motor.Enabled = false", "BallSocketConstraint", "GettingUp"):
        t.check(word in text, "concepts mention " + word, None)
