#!/usr/bin/env python3
"""
Get a Spotify refresh token for the DeskCompanion, once, on a PC.

Uses the Authorization Code flow with PKCE, so there is no client secret anywhere.
The device only stores the Client ID and the refresh token it gets from this script.

    python3 tools/spotify_login.py <client_id>            # prints the device console commands
    python3 tools/spotify_login.py <client_id> --sd /media/SDCARD   # writes DESK.CFG to the card
    python3 tools/spotify_login.py <client_id> --sd       # writes DESK.CFG to this folder
    python3 tools/spotify_login.py <client_id> --sim      # writes the simulator settings

With --sd, put the card in the device and tap Settings > Spotify > Import from SD card
(or reboot, or run 'sd import' on the console). The device deletes DESK.CFG after importing.

Before running: create an app at https://developer.spotify.com/dashboard, add the
redirect URI http://127.0.0.1:8888/callback to it, and note the Client ID.
Only the Python standard library is used.
"""

import argparse
import base64
import hashlib
import http.server
import json
import os
import secrets
import sys
import urllib.error
import urllib.parse
import urllib.request
import webbrowser

SIM_NVS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "simulator", "sim_nvs.txt")
SIM_NAMESPACE = "desk"                       # the namespace the device settings use

HOST = "127.0.0.1"
PORT = 8888
REDIRECT_URI = f"http://{HOST}:{PORT}/callback"
SCOPES = "user-read-playback-state user-modify-playback-state"
AUTHORIZE_URL = "https://accounts.spotify.com/authorize"
TOKEN_URL = "https://accounts.spotify.com/api/token"


def b64url(raw: bytes) -> str:
    return base64.urlsafe_b64encode(raw).rstrip(b"=").decode("ascii")


def make_pkce() -> tuple[str, str]:
    verifier = b64url(secrets.token_bytes(64))          # 86 characters, within the 43-128 limit
    challenge = b64url(hashlib.sha256(verifier.encode("ascii")).digest())
    return verifier, challenge


class CallbackHandler(http.server.BaseHTTPRequestHandler):
    result: dict = {}

    def do_GET(self):  # noqa: N802 (http.server naming)
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path != "/callback":
            self.send_response(404)
            self.end_headers()
            return
        query = {k: v[0] for k, v in urllib.parse.parse_qs(parsed.query).items()}
        CallbackHandler.result = query
        body = ("<html><body style='font-family:sans-serif'>"
                + ("<h2>Spotify login complete.</h2><p>You can close this tab and return to the terminal.</p>"
                   if "code" in query else
                   f"<h2>Spotify login failed</h2><p>{urllib.parse.quote(query.get('error', 'unknown error'))}</p>")
                + "</body></html>").encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):  # keep the terminal quiet
        pass


def wait_for_callback(expected_state: str) -> str:
    server = http.server.HTTPServer((HOST, PORT), CallbackHandler)
    server.timeout = 300
    try:
        server.handle_request()                 # one request is enough
    finally:
        server.server_close()
    query = CallbackHandler.result
    if not query:
        sys.exit("No response from Spotify within 5 minutes.")
    if query.get("state") != expected_state:
        sys.exit("State mismatch: the callback did not come from this login. Try again.")
    if "error" in query:
        sys.exit(f"Spotify refused the login: {query['error']}")
    return query["code"]


def exchange_code(client_id: str, code: str, verifier: str) -> dict:
    data = urllib.parse.urlencode({
        "grant_type": "authorization_code",
        "code": code,
        "redirect_uri": REDIRECT_URI,
        "client_id": client_id,
        "code_verifier": verifier,
    }).encode("ascii")
    req = urllib.request.Request(TOKEN_URL, data=data, headers={
        "Content-Type": "application/x-www-form-urlencoded",
    })
    try:
        with urllib.request.urlopen(req, timeout=15) as resp:
            return json.load(resp)
    except urllib.error.HTTPError as e:
        detail = e.read().decode("utf-8", "replace")
        sys.exit(f"Token request failed (HTTP {e.code}): {detail}")


def write_sim_nvs(client_id: str, refresh: str) -> None:
    """Store the two settings in the simulator's NVS file (one 's' entry per key, NUL-terminated hex)."""
    values = {"spotify_client": client_id, "spotify_token": refresh}
    lines = []
    if os.path.exists(SIM_NVS):
        with open(SIM_NVS) as f:
            lines = f.read().splitlines()
    kept = []
    for line in lines:
        parts = line.split()
        if len(parts) >= 2 and parts[0] == SIM_NAMESPACE and parts[1] in values:
            continue                                   # replace the old value
        kept.append(line)
    for key, value in values.items():
        kept.append(f"{SIM_NAMESPACE} {key} s {(value + chr(0)).encode('ascii').hex()}")
    with open(SIM_NVS, "w") as f:
        f.write("\n".join(kept) + "\n")
    print(f"Saved to {SIM_NVS}. Restart the simulator to load them.")


def write_desk_cfg(folder: str, client_id: str, refresh: str) -> None:
    """Write the Spotify lines of DESK.CFG, the one-time import the device reads from the uSD card.

    An existing DESK.CFG keeps its other lines (mail settings, for example); only the
    spotify.client_id and spotify.refresh_token lines are replaced.
    """
    if not os.path.isdir(folder):
        sys.exit(f"{folder} is not a folder (give the mounted uSD card, or nothing for this folder).")
    path = os.path.join(folder, "DESK.CFG")
    ours = {"spotify.client_id": client_id, "spotify.refresh_token": refresh}
    kept = []
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            for line in f.read().splitlines():
                if line.split("=", 1)[0].strip() not in ours:
                    kept.append(line)
    else:
        kept.append("# DeskCompanion settings, imported once and then deleted by the device")
    lines = kept + [f"{k}={v}" for k, v in ours.items()]
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)   # the token is a secret
    with os.fdopen(fd, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    os.chmod(path, 0o600)       # also when the file existed with wider permissions
    print(f"Wrote the Spotify lines to {path}.")


def main() -> None:
    parser = argparse.ArgumentParser(description="Get a Spotify refresh token (PKCE) for DeskCompanion.")
    parser.add_argument("client_id", nargs="?", default="", help="Spotify app Client ID")
    parser.add_argument("--sim", action="store_true", help="store the settings for the PC simulator")
    parser.add_argument("--sd", nargs="?", const=".", metavar="FOLDER",
                        help="write DESK.CFG for the uSD card into FOLDER (default: this folder)")
    args = parser.parse_args()

    client_id = args.client_id or os.environ.get("SPOTIFY_CLIENT_ID", "")
    if not client_id:
        client_id = input("Spotify Client ID: ").strip()
    if not client_id:
        sys.exit("A Client ID is needed (create the app at developer.spotify.com/dashboard).")

    verifier, challenge = make_pkce()
    state = secrets.token_urlsafe(16)
    url = AUTHORIZE_URL + "?" + urllib.parse.urlencode({
        "client_id": client_id,
        "response_type": "code",
        "redirect_uri": REDIRECT_URI,
        "scope": SCOPES,
        "state": state,
        "code_challenge_method": "S256",
        "code_challenge": challenge,
    })

    print(f"Redirect URI in the Spotify app must be exactly: {REDIRECT_URI}")
    print("Opening the Spotify login in your browser. If nothing opens, use this link:")
    print(url, "\n")
    webbrowser.open(url)
    print(f"Waiting for the login on {REDIRECT_URI} ...")

    code = wait_for_callback(state)
    tokens = exchange_code(client_id, code, verifier)
    refresh = tokens.get("refresh_token")
    if not refresh:
        sys.exit("Spotify did not return a refresh token; check the scopes and try again.")

    if args.sim:
        write_sim_nvs(client_id, refresh)
        print("Now run: cmake --build build --target run")
        return
    if args.sd:
        write_desk_cfg(args.sd, client_id, refresh)
        print("Copy it to the root of the uSD card if it is not there already, put the card in the")
        print("device and tap Settings > Spotify > Import from SD card. Do not share the file.")
        return

    print("\nLogin OK. Set these in the device console (serial):\n")
    print(f"  set spotify.client_id {client_id}")
    print(f"  set spotify.refresh_token {refresh}")
    print("\nThen run 'spotify refresh' on the device. The refresh token is a secret: do not share it.")


if __name__ == "__main__":
    main()
