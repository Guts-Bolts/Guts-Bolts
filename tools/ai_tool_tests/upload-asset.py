TITLE = "Files only on this computer: upload_asset and validate_scene find them"

import os
import struct
import tempfile


def tiny_wav(path):
    # 0.01 s of silence, 8 kHz mono 16-bit.
    frames = b"\0\0" * 80
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(frames)) + b"WAVEfmt " +
                struct.pack("<IHHIIHH", 16, 1, 1, 8000, 16000, 2, 16) + b"data" + struct.pack("<I", len(frames)) + frames)


def names(items):
    return [x.get("name") for x in items or []]


def run(m, t):
    folder = tempfile.mkdtemp(prefix="gb-local-files-")
    wav = os.path.join(folder, "upload-asset-ding.wav").replace("\\", "/")
    tiny_wav(wav)
    gone = os.path.join(folder, "upload-asset-not-there.wav").replace("\\", "/")

    # A Sound that points at a real file on this computer, one at a file that isn't there, and a
    # script that joins a folder on this computer with file names (what an AI agent did to Marble Mania).
    s1 = m.call("insert_object", kind="Sound", name="UploadAssetDing")
    m.call("set_property", object=s1["object_id"], property="SoundId", value=wav)
    s2 = m.call("insert_object", kind="Sound", name="UploadAssetGone")
    m.call("set_property", object=s2["object_id"], property="SoundId", value=gone)
    sc = m.call("create_script", parent="ServerScriptService", name="UploadAssetScript", type="Script",
                source='local DIR = "' + folder.replace("\\", "/") + '/"\n-- "C:/in/a/comment.wav" is fine\nprint(DIR .. "x.wav")')
    t.check(t.ok(sc), "a script with a folder path", sc)

    d = m.call("upload_asset", action="check")
    t.check(t.ok(d), "upload_asset check answers without signing in", d)
    t.check("upload-asset-ding.wav" in names(d.get("upload")), "a file that's here is listed to upload", d)
    t.check("upload-asset-not-there.wav" in names(d.get("blockers")), "a file that isn't here blocks publishing", d)
    folder_name = os.path.basename(folder)
    t.check(folder_name in names(d.get("blockers")), "a folder a script joins names to blocks publishing", d)
    t.check("comment.wav" not in str(d), "paths in comments don't count", d)
    t.check(d.get("ok") is False, "check says it's not ok to publish", d)

    v = m.call("validate_scene", limit=1000)
    codes = [f.get("code") for f in v.get("findings", [])]
    t.check("LOCAL_FILE" in codes, "validate_scene finds the blockers", codes)
    t.check("LOCAL_FILE_UPLOAD" in codes, "validate_scene finds the files to upload", codes)

    # Uploading needs Studio signed in (the tests' Studio never is).
    u = m.call("upload_asset", path=wav)
    t.check(not t.ok(u) and t.code(u) == "NOT_SIGNED_IN", "upload refuses when not signed in", u)
    bad = m.call("upload_asset", action="dance")
    t.check(not t.ok(bad) and "upload" in t.choices(bad), "a wrong action lists the right ones", bad)

    # Publishing refuses too (signed out here; signed in, the blockers would stop it before anything goes up).
    p = m.call("publish_game", confirm=True)
    t.check(not t.ok(p), "publish doesn't go ahead", p)

    for o in (s1, s2, sc):
        m.call("delete_object", object=o["object_id"])
    after = m.call("upload_asset", action="check")
    t.check(t.ok(after) and not after.get("blockers") and not after.get("upload"), "nothing left once they're gone", after)
