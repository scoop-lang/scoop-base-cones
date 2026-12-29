"""Exercise the installed libcups and the public Scoop API on an isolated IPP loopback server."""

import http.server
import json
import os
import shutil
import socket
import struct
import subprocess
import tempfile
import threading
import time
import tomllib
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent


def fixture():
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Count 6 /Kids [3 0 R 4 0 R 5 0 R 6 0 R 7 0 R 8 0 R] >>",
    ]
    objects += [b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 400] >>"] * 6
    pdf = b"%PDF-1.4\n" + (b"% long enough for multiple writes\n" * 4200)
    xref = b"xref\n0 9\n0000000000 65535 f \n"
    for i, obj in enumerate(objects, 1):
        xref += f"{len(pdf):010d} 00000 n \n".encode()
        pdf += f"{i} 0 obj\n".encode() + obj + b"\nendobj\n"
    return pdf + xref + b"trailer\n<< /Size 9 /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % len(pdf)


PDF = fixture()


def build(path):
    source = path / "src"
    source.mkdir(exist_ok=True)
    (source / "fixture.pdf").write_bytes(PDF)
    shutil.copyfile(HERE / "main.scoop", source / "main.scoop")
    workspace = ROOT.parents[1]
    overrides = tomllib.loads((workspace / "Cone.toml").read_text("utf-8"))["overrides"]
    paths = "\n".join(
        f'"{key}" = {{ path = {json.dumps(str(workspace / item["path"]))} }}'
        for key, item in overrides.items()
    )
    (path / "Cone.toml").write_text(f"""schema = 1
[cone]
group = "scoop.tests"
name = "cups-check"
kind = "executable"
version = "0.0.1"
[dependencies]
"scoop:scoop.core" = "0.1.0"
"scoop:scoop.std" = "0.2.0"
"scoop:scoop.printing" = {{ path = {json.dumps(str(ROOT))} }}
[overrides]
{paths}
""")
    subprocess.run(
        [os.environ.get("DRIVER", "scoop"), "build", ".", "--release"], cwd=path, check=True
    )
    return next((path / "target").glob("*/release/scoop.tests/cups-check/cups-check"))


def pack(value):
    return struct.pack(">i", value)


def text(data):
    return struct.pack(">H", len(data)) + data


def attribute(tag, name, *values):
    output = b""
    for value in values:
        output += bytes([tag]) + text(name.encode()) + text(value)
        name = ""
    return output


def read_request(data):
    offset = 8
    name = ""
    attributes = {}
    while data[offset] != 3:
        tag = data[offset]
        offset += 1
        if tag < 16:
            continue
        size = int.from_bytes(data[offset : offset + 2], "big")
        offset += 2
        if size:
            name = data[offset : offset + size].decode()
        offset += size
        length = int.from_bytes(data[offset : offset + 2], "big")
        offset += 2
        attributes.setdefault(name, []).append((tag, data[offset : offset + length]))
        offset += length
    return int.from_bytes(data[2:4], "big"), attributes, data[offset + 1 :]


HANDLING = b"separate-documents-collated-copies"
MEDIA = b"iso_a4_210x297mm"
DPI = pack(300) + pack(600) + b"\x03"


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def body(self):
        if self.headers.get("Transfer-Encoding") != "chunked":
            return self.rfile.read(int(self.headers["Content-Length"]))
        output = bytearray()
        while True:
            line = self.rfile.readline()
            if not line and self.server.mode in {"interrupt", "no-count"}:
                self.close_connection = True
                return bytes(output)
            size = int(line, 16)
            output += self.rfile.read(size)
            assert self.rfile.read(2) == b"\r\n"
            if size == 0:
                return bytes(output)

    def do_POST(self):
        try:
            self.reply()
        except Exception as error:
            self.server.errors.append(error)
            self.close_connection = True
            raise

    def reply(self):
        server = self.server
        mode = server.mode
        data = self.body()
        op, attrs, body = read_request(data)
        server.count[op] += 1
        base = f"ipp://127.0.0.1:{server.server_port}".encode()
        printer = base + b"/printers/ScoopLoopback"
        uri = base + b"/jobs/73"
        if mode == "wrong-target":
            printer = base + b"/printers/Elsewhere"
        status = 0
        result = b""
        if op in (0x4001, 0x4002, 11):  # CUPS default, configured printers, capabilities
            if mode == "auth":
                self.send_response(401)
                self.send_header("WWW-Authenticate", 'Basic realm="loopback"')
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            if mode == "empty":
                status = 0x0406
            elif mode == "unavailable":
                status = 0x0502
            else:
                result = (
                    b"\x04"
                    + attribute(0x42, "printer-name", b"ScoopLoopback")
                    + attribute(0x41, "printer-info", b"Local Test")
                    + attribute(0x45, "printer-uri-supported", printer)
                    + attribute(0x23, "printer-type", pack(0))
                    + attribute(0x23, "printer-state", pack(3))
                    + attribute(0x22, "printer-is-accepting-jobs", b"\1")
                )
                if op == 11:
                    default = 2 if mode == "changed" and server.count[4] else 1
                    fmt = b"image/png" if mode == "no-pdf" else b"application/pdf"
                    result += (
                        attribute(0x49, "document-format-supported", fmt)
                        + attribute(0x21, "copies-default", pack(default))
                        + attribute(0x22, "page-ranges-supported", b"\1")
                        + attribute(0x33, "copies-supported", pack(1) + pack(9))
                        + attribute(0x44, "media-supported", MEDIA)
                        + attribute(0x44, "media-default", MEDIA)
                        + attribute(0x44, "sides-supported", b"two-sided-long-edge")
                        + attribute(
                            0x44,
                            "multiple-document-handling-supported",
                            HANDLING,
                            b"separate-documents-uncollated-copies",
                        )
                        + attribute(0x44, "print-color-mode-supported", b"color")
                        + attribute(0x44, "print-scaling-supported", b"fit")
                        + attribute(0x23, "orientation-requested-supported", pack(3))
                        + attribute(0x32, "printer-resolution-supported", DPI)
                    )
        elif op in (4, 5):  # Validate-Job, Create-Job
            assert attrs["printer-uri"] == [(0x45, printer)]
            assert attrs["ipp-attribute-fidelity"] == [(0x22, b"\1")]
            if mode == "defaults":
                assert "page-ranges" not in attrs
                assert "copies" not in attrs
            else:
                assert attrs["page-ranges"] == [(0x33, pack(2) * 2), (0x33, pack(4) + pack(5))]
                assert attrs["copies"] == [(0x21, pack(2))]
                assert attrs["multiple-document-handling"] == [(0x44, HANDLING)]
                assert attrs["media"] == [(0x44, MEDIA)]
                assert attrs["sides"] == [(0x44, b"two-sided-long-edge")]
                assert attrs["orientation-requested"] == [(0x23, pack(3))]
                assert attrs["print-color-mode"] == [(0x44, b"color")]
                assert attrs["print-scaling"] == [(0x44, b"fit")]
                assert attrs["printer-resolution"] == [(0x32, DPI)]
            assert not body
            if op == 4:
                assert attrs["document-format"] == [(0x49, b"application/pdf")]
                if mode == "reject":
                    status = 0x040B
                    result = b"\x05" + attribute(0x44, "sides", b"two-sided-long-edge")
            else:
                result = (
                    b"\x02" + attribute(0x21, "job-id", pack(73)) + attribute(0x45, "job-uri", uri)
                )
        elif op in (6, 8, 9):  # Send-Document, Cancel-Job, Get-Job-Attributes
            assert attrs["printer-uri"] == [(0x45, printer)]
            assert attrs["job-id"] == [(0x21, pack(73))]
            if op == 9:
                if mode in {"interrupt", "no-count"} and server.count[9] == 1:
                    # Let the caller register its progress observer before the first write.
                    time.sleep(0.1)
                uuid = (
                    b"urn:uuid:other" if mode == "reused" and server.count[6] else b"urn:uuid:ours"
                )
                if mode == "wrong-printer":
                    printer = base + b"/printers/Elsewhere"
                result = (
                    b"\x02"
                    + attribute(0x21, "job-id", pack(73))
                    + attribute(0x45, "job-uri", uri)
                    + attribute(0x45, "job-printer-uri", printer)
                    + (b"" if mode == "private" else attribute(0x45, "job-uuid", uuid))
                    + attribute(0x23, "job-state", pack(7 if server.count[8] else 3))
                    + (
                        b""
                        if mode == "no-count"
                        else attribute(0x21, "job-impressions-completed", pack(0))
                    )
                )
            elif op == 6:
                if mode == "send-rejected":
                    status = 0x040B
                if mode in {"interrupt", "no-count"}:
                    assert (
                        self.close_connection and 0 < len(body) < len(PDF) and PDF.startswith(body)
                    )
                    return
                assert body == PDF
                assert attrs["document-format"] == [(0x49, b"application/pdf")]
                assert attrs["last-document"] == [(0x22, b"\1")]
                assert "page-ranges" not in attrs
        else:
            raise AssertionError(f"unexpected IPP operation {op}")

        if mode == {5: "lost-create", 6: "lost", 8: "lost-cancel"}.get(op):
            self.close_connection = True
            self.connection.shutdown(socket.SHUT_RDWR)
            return
        response = (
            data[:2]
            + struct.pack(">H", status)
            + data[4:8]
            + b"\x01"
            + attribute(0x47, "attributes-charset", b"utf-8")
            + attribute(0x48, "attributes-natural-language", b"en")
            + result
            + b"\x03"
        )
        self.send_response(200)
        self.send_header("Content-Type", "application/ipp")
        self.send_header("Content-Length", str(len(response)))
        self.end_headers()
        self.wfile.write(response)


def exercise(binary, mode):
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        server.mode, server.count, server.errors = mode, Counter(), []
        thread = threading.Thread(target=server.serve_forever, args=(0.05,))
        thread.start()
        target = f"127.0.0.1:{server.server_port}"
        try:
            with tempfile.TemporaryDirectory() as home:
                env = {
                    "HOME": home,
                    "CUPS_SERVER": target,
                    "CUPS_SERVERROOT": home,
                    "LPDEST": "ScoopLoopback",
                    "PATH": os.environ["PATH"],
                }
                result = subprocess.run(
                    [binary, target, mode],
                    env=env,
                    timeout=20,
                    stdin=subprocess.DEVNULL,
                    check=False,
                )
        finally:
            server.shutdown()
            thread.join()
        print(mode, server.count, flush=True)
        assert not server.errors, server.errors
        result.check_returncode()
        created = mode in {
            "normal",
            "defaults",
            "reused",
            "lost",
            "lost-create",
            "lost-cancel",
            "send-rejected",
            "wrong-printer",
            "private",
            "interrupt",
            "no-count",
        }
        assert server.count[5] == int(created)
        assert server.count[6] == int(created and mode not in {"lost-create", "wrong-printer"})
        assert server.count[8] == int(
            mode in {"normal", "defaults", "lost-cancel", "send-rejected", "interrupt", "no-count"}
        )


def suite(tool):
    for mode in [
        "normal",
        "defaults",
        "reject",
        "reused",
        "wrong-printer",
        "lost",
        "lost-create",
        "lost-cancel",
        "send-rejected",
        "no-pdf",
        "changed",
        "auth",
        "unavailable",
        "empty",
        "wrong-target",
        "private",
        "interrupt",
        "no-count",
    ]:
        exercise(tool, mode)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        suite(build(Path(tmp)))
