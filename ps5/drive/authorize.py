#!/usr/bin/env python3
"""Authorises this program to read a Google Drive, once, on a computer.

A console has no browser to sign in with, and Google's sign-in by code on a
second screen does not grant access to files the program did not create. So
the sign-in happens here, in this computer's browser, and what it yields (a
token that renews itself) is written to a small file the console is given:

    ps5/drive/authorize.py <client file> [--out drive.json]
                           [--send ftp://<console>:2121/data/keisho/drive.json]

<client file> is the OAuth client downloaded from the Google Cloud console
(APIs & Services > Credentials > Create credentials > OAuth client ID >
Desktop app > Download JSON). The project needs the Google Drive API enabled
and, under Audience, the publishing status "In production": while it is
"Testing", Google expires the token after seven days.

The access asked for is read-only (drive.readonly): the program lists and
downloads, and cannot change or delete anything in the Drive.

The file written holds the key to reading that Drive. Keep it out of any
repository and give it only to your own consoles. Access is withdrawn at
https://myaccount.google.com/permissions

Python 3.8 or later, standard library only.
"""

import argparse
import base64
import ftplib
import hashlib
import http.server
import json
import os
import secrets
import sys
import urllib.parse
import urllib.request
import webbrowser

SCOPE = "https://www.googleapis.com/auth/drive.readonly"
AUTH_URL = "https://accounts.google.com/o/oauth2/v2/auth"
TOKEN_URL = "https://oauth2.googleapis.com/token"
ABOUT_URL = "https://www.googleapis.com/drive/v3/about?fields=user(emailAddress)"


def read_client(path):
    with open(path, encoding="utf-8") as handle:
        data = json.load(handle)
    client = data.get("installed")
    if client is None:
        kind = ", ".join(data) or "nothing"
        sys.exit(f"{path} is not a Desktop app client (it holds: {kind}). "
                 "Create the OAuth client with the type 'Desktop app'.")
    return client["client_id"], client["client_secret"]


class Landing(http.server.BaseHTTPRequestHandler):
    """Receives Google's redirect on the loopback address, once."""

    answer = None

    def do_GET(self):
        query = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
        if "code" not in query and "error" not in query:
            self.send_error(404)
            return
        Landing.answer = query
        done = "error" not in query
        text = ("Authorised. You can close this tab and go back to the terminal."
                if done else "Not authorised: " + query["error"][0])
        body = f"<!doctype html><meta charset=utf-8><title>Drive</title><p>{text}</p>".encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


def post(url, fields):
    request = urllib.request.Request(url, urllib.parse.urlencode(fields).encode())
    try:
        with urllib.request.urlopen(request, timeout=30) as reply:
            return json.load(reply)
    except urllib.error.HTTPError as error:
        sys.exit(f"Google refused: {error.code} {error.read().decode(errors='replace')}")


def authorise(client_id, client_secret):
    server = http.server.HTTPServer(("127.0.0.1", 0), Landing)
    redirect = f"http://127.0.0.1:{server.server_port}"
    verifier = secrets.token_urlsafe(64)
    challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).rstrip(b"=").decode()
    state = secrets.token_urlsafe(16)
    url = AUTH_URL + "?" + urllib.parse.urlencode({
        "client_id": client_id,
        "redirect_uri": redirect,
        "response_type": "code",
        "scope": SCOPE,
        "access_type": "offline",   # a token that renews itself
        "prompt": "consent",        # and is issued again if this is run twice
        "code_challenge": challenge,
        "code_challenge_method": "S256",
        "state": state,
    })
    print("Opening the browser to sign in. If it does not open, visit:\n\n  " + url + "\n")
    webbrowser.open(url)
    while Landing.answer is None:
        server.handle_request()
    server.server_close()

    answer = Landing.answer
    if "error" in answer:
        sys.exit("Not authorised: " + answer["error"][0])
    if answer.get("state", [""])[0] != state:
        sys.exit("The answer did not come from the sign-in this script started.")

    tokens = post(TOKEN_URL, {
        "client_id": client_id,
        "client_secret": client_secret,
        "code": answer["code"][0],
        "code_verifier": verifier,
        "grant_type": "authorization_code",
        "redirect_uri": redirect,
    })
    if "refresh_token" not in tokens:
        sys.exit("Google sent no renewing token. Withdraw the access at "
                 "https://myaccount.google.com/permissions and run this again.")
    return tokens


def whose(access_token):
    request = urllib.request.Request(ABOUT_URL, headers={"Authorization": "Bearer " + access_token})
    with urllib.request.urlopen(request, timeout=30) as reply:
        return json.load(reply)["user"]["emailAddress"]


def send(path, target):
    parts = urllib.parse.urlparse(target)
    if parts.scheme != "ftp" or not parts.hostname or not parts.path:
        sys.exit("--send takes ftp://<host>[:port]/<path on the console>")
    with ftplib.FTP() as ftp:
        ftp.connect(parts.hostname, parts.port or 21, timeout=20)
        ftp.login(parts.username or "anonymous", parts.password or "")
        with open(path, "rb") as handle:
            ftp.storbinary("STOR " + parts.path, handle)


def main():
    parser = argparse.ArgumentParser(description="Authorise read-only access to a Google Drive.")
    parser.add_argument("client", help="the Desktop app OAuth client JSON from the Google Cloud console")
    parser.add_argument("--out", default="drive.json", help="where to write the token file (default: drive.json)")
    parser.add_argument("--folder", help="the Drive folder with the games: its name, or the link the Drive gives "
                        "for it. Kept in the token file, for a device with no keyboard to name it on")
    parser.add_argument("--send", metavar="FTP_URL", help="also send the file to a console over FTP")
    arguments = parser.parse_args()

    client_id, client_secret = read_client(arguments.client)
    tokens = authorise(client_id, client_secret)
    account = whose(tokens["access_token"])

    # Only what renewing needs. The short-lived access token is not kept.
    content = {
        "format": 1,
        "client_id": client_id,
        "client_secret": client_secret,
        "refresh_token": tokens["refresh_token"],
    }
    if arguments.folder:
        content["folder"] = arguments.folder
    descriptor = os.open(arguments.out, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(descriptor, "w", encoding="utf-8") as handle:
        json.dump(content, handle, indent=2)
        handle.write("\n")
    print(f"Authorised for {account}. Wrote {arguments.out} (keep it private).")

    if arguments.send:
        send(arguments.out, arguments.send)
        print(f"Sent to {arguments.send}")


if __name__ == "__main__":
    main()
