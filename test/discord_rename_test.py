"""5.02.98: Discord username change -> the MP accounts follow (python3 test/discord_rename_test.py)."""
import os, sys, tempfile, secrets, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "discordbot"))
from authcore import AuthCore
from cryptography.hazmat.primitives.asymmetric import ec
k = ec.generate_private_key(ec.SECP256R1()).private_numbers().private_value
c = AuthCore("%064x" % k, os.path.join(tempfile.mkdtemp(), "a.db"))
ok, msg, _ = c.create_by_discord(111, "oldname", "Player1", "secret12", "Male", 20)
assert ok, msg
c.create_by_discord(111, "oldname", "Player2", "secret12", "Male", 20)
c.create_by_discord(222, "other", "Other1", "secret12", "Male", 20)
# a logged-in phone session
dev = secrets.token_hex(16)
s = {"sid": "S1", "key": os.urandom(32), "seen": int(time.time()), "dev": dev}
c.sessions["S1"] = s
r = c._handle(s, {"op": "login", "user": "Player1", "pass": "secret12", "dev": dev})
assert r["ok"] == 1 and s["sess"] == r["sess"]
s2 = {"sid": "S2", "key": os.urandom(32), "seen": int(time.time()), "vdiscord": "111", "vname": "oldname", "vpush": {"dname": "oldname"}}
c.sessions["S2"] = s2
assert c.discord_names() == {"111": "oldname", "222": "other"}
n, old, pushes = c.rename_discord(111, "newname")
assert (n, old) == (2, "oldname"), (n, old)
assert len(pushes) == 1 and pushes[0][0] == "S1", pushes
assert s2["vname"] == "newname" and s2["vpush"]["dname"] == "newname"
assert c._account("user_lc", "player1")["discord_name"] == "newname"
assert c._account("user_lc", "player2")["discord_name"] == "newname"
assert c._account("user_lc", "other1")["discord_name"] == "other"
st = c._handle(s, {"op": "stats", "sess": r["sess"], "dev": dev}); assert st["discord"] == "newname"
sy = c._sync_answer(s, r["sess"]); assert sy["discord"] == "newname" and sy["user"] == "Player1"
assert c.rename_discord(111, "newname")[0] == 0            # no change -> nothing
assert c.rename_discord(111, "")[0] == 0
assert c.rename_discord(111, "bad|na=me\n")[0] == 2 and c._account("user_lc","player1")["discord_name"] == "badname"
print("rename tests ok")
