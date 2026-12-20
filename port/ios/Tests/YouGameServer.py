"""Run the desktop YouGame test server with distinct device profiles for two iOS clients."""
from pathlib import Path
import sys
import socketserver

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/yougame_fake"))
import fake_site as site

class Phones(site.Handler):
    def route(self, method, path, query, headers, body):
        status, reply = super().route(method, path, query, headers, body)
        if status == 200 and path == "/oauth/device_authorization":
            # The client validates production hostnames, but tests never open the approval URL.
            reply["verification_uri"] = reply["verification_uri_complete"] = "https://yougame.co/device"
        if status == 200 and path == "/oauth/token":
            user = site.STATE.users[reply["access_token"]]
            if user["id"] == "user-linux":
                idx = len(site.STATE.users)
                user.update(id=f"phone-{idx}", code=f"SIM#{idx}", name=f"Phone {idx}")
        if status == 200 and path == "/api/multiplayer/code":
            user = site.STATE.user_for(headers)
            reply.update(account=user["id"], name=user["name"])
        if status == 200 and path == "/api/multiplayer/ticket":
            # Stub ticket origin is mapped back to the local port by the test transport.
            reply["url"] = "wss://rooms.example.invalid"
        return status, reply

site.STATE = site.State("")
site.STATE.stale_homes = set()
with site.Server(("127.0.0.1", 0), Phones) as server:
    Path(sys.argv[1]).write_text(str(server.server_address[1]))
    server.serve_forever()
