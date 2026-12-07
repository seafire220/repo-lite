#!/usr/bin/env python3
"""Send a Lite character to the device, as Character Studio's "Send to device" does (the main project's
studio/app.py): log in to the device's settings page with its password, then hand it the character file, which it
checks and installs (replacing one of the same name, its memories and choices kept; the first one is shown at once,
others are chosen on the settings page).

    send_to_device.py CHARACTER.char ADDRESS

ADDRESS is the device's address on the home network (as its screen shows it, or lite-host serve's 127.0.0.1:8080
on a computer). The password is asked for, or read from LITE_DEVICE_PASSWORD; it is never written anywhere. Only
the Python standard library is needed.
"""
import getpass
import json
import os
import re
import sys
import urllib.error
import urllib.request

# A host name or an IP address, with a port or not (Character Studio's own check).
ADDRESS = re.compile(r"^(\[[0-9a-fA-F:.]+\]|[A-Za-z0-9](?:[A-Za-z0-9.-]{0,251}[A-Za-z0-9])?)(:\d{1,5})?$")


class SendError(ValueError):
    pass


def _ask(method, url, body, headers, timeout):
    request = urllib.request.Request(url, data=body, method=method, headers=headers)
    try:
        with urllib.request.urlopen(request, timeout=timeout) as r:
            return r.status, r.read().decode("utf-8", "replace"), r.headers.get_all("Set-Cookie") or []
    except urllib.error.HTTPError as error:
        return error.code, error.read().decode("utf-8", "replace"), []


def send(data, address, password, timeout=120):
    """Log in to the device at `address` and add (or update) the character in `data`; its id on the device, or a
    SendError in Character Studio's words."""
    if not ADDRESS.match(address or ""):
        raise SendError("the device's address looks wrong (for example: companion.local or 192.168.1.20)")
    base = "http://%s" % address
    headers = {"X-Companion": "1"}
    try:
        status, text, cookies = _ask("POST", base + "/api/login", json.dumps({"password": password}).encode(),
                                     dict(headers, **{"Content-Type": "application/json"}), timeout)
        if status == 401:
            raise SendError("the device did not accept that password")
        if status == 429:
            raise SendError(text)
        if status == 403:
            raise SendError("the device only accepts characters from its own home network")
        if status != 200:
            raise SendError("the device answered %d: %s" % (status, text[:200]))
        session = next((c.split(";", 1)[0] for c in cookies if c.startswith("companion_session=")), "")
        status, text, _ = _ask("POST", base + "/api/characters?replace=1", data,
                               dict(headers, **{"Content-Type": "application/octet-stream", "Cookie": session}), timeout)
        if status != 200:
            raise SendError("the device refused the character: %s" % text[:300])
        return json.loads(text).get("id")
    except (urllib.error.URLError, OSError) as error:
        raise SendError("could not reach the device at %s (%s). Is it on, and on this network?"
                        % (address, type(error).__name__))


def password_from_owner():
    """The device's password: from LITE_DEVICE_PASSWORD, or asked for (never shown or kept)."""
    return os.environ.get("LITE_DEVICE_PASSWORD") or getpass.getpass("The device's settings-page password: ")


def main(argv):
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    with open(argv[1], "rb") as f:
        data = f.read()
    try:
        cid = send(data, argv[2], password_from_owner())
    except SendError as error:
        print("not sent: %s" % error, file=sys.stderr)
        return 1
    print("sent: %s is on the device" % cid)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
