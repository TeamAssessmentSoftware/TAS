import base64
import binascii
import hashlib
import io
import json
import pathlib
import re
import sys
import zipfile

repo = pathlib.Path(sys.argv[1])
out = pathlib.Path(sys.argv[2])
vectors = repo / "tests" / "vectors"
HEX = re.compile(r"^(?:[0-9a-fA-F]{2}){4,}$")


def strings(node):
    if isinstance(node, dict):
        for value in node.values():
            yield from strings(value)
    elif isinstance(node, list):
        for value in node:
            yield from strings(value)
    elif isinstance(node, str):
        yield node


def save(corpus, data):
    folder = out / corpus
    folder.mkdir(parents=True, exist_ok=True)
    (folder / hashlib.sha1(data).hexdigest()).write_bytes(data)


def binaries(text):
    compact = text.replace(" ", "")
    if HEX.match(compact):
        yield binascii.unhexlify(compact)
    elif len(text) >= 12 and re.fullmatch(r"[A-Za-z0-9+/=]+", text) and len(text) % 4 == 0:
        try:
            yield base64.b64decode(text, validate=True)
        except binascii.Error:
            pass


sources = {"takproto.json": ["tak_proto"], "mavlink.json": ["mavlink"], "meshtastic.json": ["mesh"]}
for name in ["takproto.json", "cot.json", "mavlink.json", "meshtastic.json", "nmea.json"]:
    data = json.loads((vectors / name).read_text())
    for text in strings(data):
        stripped = text.lstrip()
        if stripped.startswith("<"):
            save("tak_xml", text.encode())
            save("cot", text.encode())
            save("zip_cot", text.encode())
        elif stripped[:1] in "$!" and name == "nmea.json":
            save("nmea", text.encode())
            save("nmea", (text + "\r\n").encode())
        for blob in binaries(text):
            for corpus in sources.get(name, []):
                save(corpus, blob)

cots = sorted((out / "zip_cot").glob("*"))[:3] if (out / "zip_cot").exists() else []
for index, cot in enumerate(cots or [None]):
    buffer = io.BytesIO()
    method = zipfile.ZIP_DEFLATED if index % 2 == 0 else zipfile.ZIP_STORED
    with zipfile.ZipFile(buffer, "w", method) as z:
        z.writestr("MANIFEST/manifest.xml",
                   '<MissionPackageManifest version="2"><Configuration><Parameter name="uid" value="u-%d"/>'
                   '<Parameter name="name" value="pkg%d"/></Configuration><Contents>'
                   '<Content ignore="false" zipEntry="a/item.cot"><Parameter name="uid" value="x-%d"/></Content>'
                   '</Contents></MissionPackageManifest>' % (index, index, index))
        z.writestr("a/item.cot", cot.read_bytes() if cot else b"<event/>")
    save("zip", buffer.getvalue())
for corpus in sorted(p.name for p in out.iterdir()):
    print(corpus, len(list((out / corpus).iterdir())))
