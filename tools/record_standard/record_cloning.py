"""Record how Standard clones a voice (its core/companion/providers.py: clone_voice and the five services' calls),
for Lite's (core/src/lite/core/cloning.*) to be checked against: the requests it sends each service (where, the
headers that carry the key and the API's version, the form's fields or the JSON, the recording as its checksum),
what it reads from the replies, and its words when something fails; and its small rules (what a recording is from
its first bytes, the language each service is told, MiniMax's id for a new voice).

    python3 tools/record_standard/record_cloning.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Standard's own
calls run, sent to a stand-in for the services on this computer (their addresses changed for the run, nothing else),
which answers each request with the reply the case gives. The result goes to fixtures/cloning.json. With --check,
nothing is written: it fails if MAIN does otherwise now.
"""
import asyncio
import base64
import hashlib
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "cloning.json")
TOKEN = "0a1b2c3d"   # MiniMax's random part, fixed for the recording


def wav(n=600):
    data = bytes((i * 37) % 256 for i in range(n))
    return b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, 24000, 48000, 2, 16) \
        + b"data" + struct.pack("<I", len(data)) + data


SAMPLES = {
    "wav": wav(),
    "mp3": b"ID3\x04\x00\x00\x00\x00\x00\x00" + bytes((i * 11) % 256 for i in range(300)),
    "ogg": b"OggS\x00\x02" + bytes((i * 7) % 256 for i in range(200)),
}

OK = 200


def reply(status, body):
    return {"status": status, "body": body if isinstance(body, str) else json.dumps(body)}


KEY = "sk-test-not-real-0123456789"
CASES = [
    # ElevenLabs
    {"service": "elevenlabs", "name": "Pip the Fox", "sample": "wav", "replies": [reply(OK, {"voice_id": "el-voice-1"})]},
    {"service": "elevenlabs", "name": "N" * 120, "sample": "mp3", "replies": [reply(201, {"voice_id": "el-voice-2", "x": 1})]},
    {"service": "elevenlabs", "name": "", "sample": "ogg", "replies": [reply(OK, {"voice_id": "el-voice-3"})]},
    {"service": "elevenlabs", "name": "Pip", "sample": "wav",
     "replies": [reply(401, {"detail": {"status": "invalid_api_key", "message": "Invalid API key"}})]},
    {"service": "elevenlabs", "name": "Pip", "sample": "wav", "replies": [reply(OK, {"name": "no id here"})]},
    {"service": "elevenlabs", "name": "Pip", "sample": "wav", "replies": [reply(500, "upstream exploded")]},
    {"service": "elevenlabs", "name": "Pip", "sample": "wav",
     "replies": [reply(429, {"detail": {"message": "Too many concurrent requests"}})]},
    # Cartesia
    {"service": "cartesia", "name": "Pip the Fox", "sample": "wav", "language": "pt_BR",
     "replies": [reply(OK, {"id": "ca-voice-1", "name": "Pip the Fox"})]},
    {"service": "cartesia", "name": "Pip", "sample": "ogg", "language": "auto", "key": "Bearer sk-already-bearer",
     "replies": [reply(201, {"id": "ca-voice-2"})]},
    {"service": "cartesia", "name": "Pip", "sample": "wav", "language": "French",
     "replies": [reply(403, {"error": {"message": "forbidden"}})]},
    {"service": "cartesia", "name": "Pip", "sample": "wav", "replies": [reply(OK, {"voice": "ca-voice-3"})]},
    # Fish Audio
    {"service": "fishaudio", "name": "Pip the Fox", "sample": "mp3", "replies": [reply(OK, {"_id": "fa-model-1", "title": "x"})]},
    {"service": "fishaudio", "name": "Pip", "sample": "wav", "replies": [reply(201, {"id": "fa-model-2"})]},
    {"service": "fishaudio", "name": "Pip", "sample": "ogg", "replies": []},
    {"service": "fishaudio", "name": "Pip", "sample": "wav", "replies": [reply(404, {"message": "no such model type"})]},
    # Inworld AI
    {"service": "inworld", "name": "Pip the Fox", "sample": "wav", "language": "en_gb", "key": "aW53b3JsZDp0ZXN0",
     "replies": [reply(OK, {"voice": {"voiceId": "iw-voice-1", "displayName": "Pip the Fox"}})]},
    {"service": "inworld", "name": "Pip", "sample": "mp3", "language": "auto", "key": "Basic aW53b3JsZDp0ZXN0",
     "replies": [reply(OK, {"voiceId": "iw-voice-2"})]},
    {"service": "inworld", "name": "Pip", "sample": "wav", "language": "zh-hant-tw", "key": "aW53b3JsZDp0ZXN0",
     "replies": [reply(OK, {"voice": {"voiceId": "iw-voice-3"}})]},
    {"service": "inworld", "name": "Pip", "sample": "wav", "language": "123", "key": "aW53b3JsZDp0ZXN0",
     "replies": [reply(OK, {"voice": {}})]},
    {"service": "inworld", "name": "Pip", "sample": "wav", "key": "aW53b3JsZDp0ZXN0", "pad_to": 13 * 1024 * 1024, "replies": []},
    # MiniMax: the recording uploaded, cloned from, the new voice saying a word
    {"service": "minimax", "name": "Pip the Fox", "sample": "mp3",
     "replies": [reply(OK, {"file": {"file_id": 314159265}, "base_resp": {"status_code": 0, "status_msg": "success"}}),
                 reply(OK, {"base_resp": {"status_code": 0, "status_msg": "success"}}),
                 reply(OK, {"data": {"audio": "00"}, "base_resp": {"status_code": 0}})]},
    {"service": "minimax", "name": "Ñandú ★ 42", "sample": "wav",
     "replies": [reply(OK, {"file": {"file_id": "file-abc"}}), reply(OK, {}), reply(500, "the first word failed")]},
    {"service": "minimax", "name": "123 go", "sample": "wav",
     "replies": [reply(OK, {"base_resp": {"status_code": 1002, "status_msg": "rate limited"}})]},
    {"service": "minimax", "name": "Pip", "sample": "wav", "replies": [reply(OK, {"file": {}})]},
    {"service": "minimax", "name": "Pip", "sample": "wav",
     "replies": [reply(OK, {"file": {"file_id": 7}}), reply(OK, {"base_resp": {"status_code": 1004, "status_msg": "bad key"}})]},
    {"service": "minimax", "name": "Pip", "sample": "wav",
     "replies": [reply(OK, {"file": {"file_id": 7}}), reply(OK, {"base_resp": {"status_code": 2013, "status_msg": "audio too short"}})]},
    {"service": "minimax", "name": "Pip", "sample": "ogg", "replies": []},
    # No key
    {"service": "cartesia", "name": "Pip", "sample": "wav", "key": "", "replies": []},
]

SNIFF = ["", "RIFF", "RIFF\x00\x00\x00\x00WAVE", "RIFF\x00\x00\x00\x00AVI ", "RIFF\x00\x00\x00\x00\x00\x00\x00\x00",
         "RIFF\x00\x00\x00\x00WA", "ID3\x03", "\xff\xfb\x90\x00", "\xff\xe3\x00\x00", "\xff\xd8\xff\xe0", "fLaC\x00",
         "OggS\x00", "\x1a\x45\xdf\xa3\x01", "\x00\x00\x00\x20ftypM4A ", "\x00\x00\x00\x20ftyp", "hello world!"]
CARTESIA = ["en", "", "  ", "EN-us", "pt_BR", "auto", "AUTO", "fra", "e1", "zh-Hant", " de ", "-", "x"]
INWORLD = ["en", "", "  ", "en_gb", "EN-us", "auto", "Auto", "zh-hant-tw", "es-419", "123", "e", "fra-ca", "ja-JP", "en-",
           " pt_br "]
MINIMAX = ["Pip the Fox", "", "voice", "Ñandú ★ 42", "123 go", "---", "_x_", "a" * 50, "Pip--the__Fox!!", "  ", "x-", "日本"]


def mask(value, key):
    return value.replace(key, "KEY") if key else value


async def record_case(case, providers, site, seen):
    """Run Standard's clone_voice for a case against the stand-in, which answers with the case's replies."""
    key = case.get("key", KEY)
    sample = SAMPLES[case["sample"]]
    if case.get("pad_to"):
        sample = sample + b"\x00" * (case["pad_to"] - len(sample))
    seen.clear()
    site["replies"] = list(case["replies"])
    site["key"] = key
    out = {k: case[k] for k in ("service", "name", "sample") if k in case}
    for k in ("language", "key", "pad_to"):
        if k in case:
            out[k] = case[k]
    out["replies"] = case["replies"]
    try:
        voice = await providers.clone_voice(case["service"], key, case["name"], sample, language=case.get("language", "en"))
        out["voice"], out["error"], out["retry"] = voice, None, False
    except providers.ProviderError as error:
        out["voice"], out["error"], out["retry"] = None, str(error), bool(getattr(error, "retry", False))
    out["requests"] = list(seen)
    return out


async def read_request(request, key):
    """What a request sent, as the stand-in reads it."""
    headers = {}
    for name in ("Authorization", "xi-api-key", "Cartesia-Version"):
        if name in request.headers:
            headers[name.lower()] = mask(request.headers[name], key)
    kind = (request.headers.get("Content-Type") or "").split(";")[0].strip()
    headers["content-type"] = kind
    got = {"method": request.method, "path": request.path, "headers": headers}
    if kind == "multipart/form-data":
        parts = []
        reader = await request.multipart()
        while True:
            part = await reader.next()
            if part is None:
                break
            data = await part.read(decode=False)
            if part.filename:
                parts.append({"name": part.name, "filename": part.filename,
                              "content_type": part.headers.get("Content-Type", ""),
                              "sha256": hashlib.sha256(bytes(data)).hexdigest(), "size": len(data)})
            else:
                parts.append({"name": part.name, "value": bytes(data).decode("utf-8")})
        got["form"] = parts
    else:
        body = await request.read()
        data = json.loads(body) if body else None
        for s in (data or {}).get("voiceSamples", []) if isinstance(data, dict) else []:
            audio = base64.b64decode(s.pop("audioData"))
            s["audio_sha256"] = hashlib.sha256(audio).hexdigest()
        got["json"] = data
    return got


async def run(providers):
    from aiohttp import web
    seen, site = [], {"replies": [], "key": KEY}

    async def handle(request):
        seen.append(await read_request(request, site["key"]))
        r = site["replies"].pop(0) if site["replies"] else {"status": 599, "body": "no reply was given for this request"}
        return web.Response(status=r["status"], text=r["body"], content_type="application/json")

    app = web.Application(client_max_size=64 * 1024 * 1024)
    app.router.add_route("*", "/{tail:.*}", handle)
    runner = web.AppRunner(app)
    await runner.setup()
    server = web.TCPSite(runner, "127.0.0.1", 0)
    await server.start()
    port = server._server.sockets[0].getsockname()[1]
    base = "http://127.0.0.1:%d" % port
    # The services' addresses, for the run: each keeps its own path (Lite's are the real ones).
    providers.ElevenLabsTTS.base_url = base + "/v1"
    providers.CartesiaTTS.base_url = base
    providers.FishAudioTTS.base_url = base
    providers.InworldTTS.base_url = base
    providers.MiniMaxTTS.base_url = base + "/v1"
    try:
        return [await record_case(case, providers, site, seen) for case in CASES]
    finally:
        await runner.cleanup()


def record(providers):
    providers.secrets.token_hex = lambda n=None: TOKEN
    out = {"note": "Made by tools/record_standard/record_cloning.py from the main project; do not edit.",
           "token": TOKEN, "key": KEY,
           "samples": {k: base64.b64encode(v).decode("ascii") for k, v in SAMPLES.items()},
           "services": [{"id": pid, "label": info["label"], "secret": info["secret"], "max_bytes": info["max_bytes"],
                         "formats": list(info["formats"]), "languages": bool(info["languages"])}
                        for pid, info in providers.VOICE_CLONING_PROVIDERS.items()],
           "cases": asyncio.run(run(providers)), "sniff": [], "cartesia_language": [], "inworld_language": [],
           "minimax_voice_id": []}
    for text in SNIFF:
        data = text.encode("latin-1")
        try:
            ext, kind = providers.sniff_audio(data)
            out["sniff"].append({"hex": data.hex(), "ext": ext, "type": kind})
        except providers.ProviderError as error:
            out["sniff"].append({"hex": data.hex(), "error": str(error)})
    out["cartesia_language"] = [[v, providers._cartesia_lang(v)] for v in CARTESIA]
    out["inworld_language"] = [[v, providers._inworld_lang(v)] for v in INWORLD]
    out["minimax_voice_id"] = [[v, providers._minimax_voice_id(v)] for v in MINIMAX]
    return out


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    import companion.providers as providers  # noqa: E402  (the main project's)
    now = json.loads(json.dumps(record(providers)))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if kept != now:
            print("fixtures/cloning.json no longer matches the main project: record it again")
            return 1
        print("fixtures/cloning.json matches the main project")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, indent=1, ensure_ascii=False)
        f.write("\n")
    print("wrote", os.path.relpath(FIXTURE), "-", len(now["cases"]), "cases")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
