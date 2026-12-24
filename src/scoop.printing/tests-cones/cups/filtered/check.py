"""Internal Docker entry point. The host command is python3 ../run_filtered.py."""

import os
from pathlib import Path
import subprocess
import time


def command(*args):
    subprocess.run(args, check=True, timeout=25)


def fixture():
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Count 6 /Kids [3 0 R 4 0 R 5 0 R 6 0 R 7 0 R 8 0 R] >>",
    ]
    for i in range(6):
        page = ("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] "
                f"/Resources << >> /Contents {9 + i} 0 R >>")
        objects.append(page.encode())
    for i in range(1, 7):
        # A distinct red channel per page survives the PDF filters and Poppler conversion.
        stream = f"0.{i} 0.3 0.7 rg 0 0 595 842 re f\n".encode()
        objects.append(f"<< /Length {len(stream)} >>\nstream\n".encode() + stream + b"endstream")
    pdf = b"%PDF-1.4\n"
    xref = b"xref\n0 15\n0000000000 65535 f \n"
    for i, obj in enumerate(objects, 1):
        xref += f"{len(pdf):010d} 00000 n \n".encode()
        pdf += f"{i} 0 obj\n".encode() + obj + b"\nendobj\n"
    return pdf + xref + b"trailer\n<< /Size 15 /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % len(pdf)


def verify():
    files = list(Path("/tmp/scoop-fixture").glob("*.pdf"))
    assert len(files) == 1, files
    command("pdftoppm", "-scale-to", "72", files[0], "page")
    observed = []
    for image in sorted(Path.cwd().glob("page-*.ppm")):
        with image.open("rb") as stream:
            assert stream.readline().strip() == b"P6"
            width, height = map(int, stream.readline().split())
            assert stream.readline().strip() == b"255"
            red = stream.read()[(height // 2 * width + width // 2) * 3]
            observed.append(round(red * 10 / 255))
    assert observed == [2, 4, 5, 2, 4, 5], observed
    print("One CUPS job. Verified filtered source pages", observed)


if __name__ == "__main__":
    socket = Path("/run/cups/scoop.sock")
    if (not Path("/.dockerenv").exists() or os.getenv("CUPS_SERVER") != str(socket)
            or Path.cwd() != Path("/probe") or socket.exists()
            or {p.name for p in Path("/sys/class/net").iterdir()} != {"lo"}):
        raise SystemExit("Refusing to run outside the network-isolated Docker fixture")
    Path("pages.pdf").write_bytes(fixture())
    command("cupsd", "-c", "/etc/cups/scoop.conf")
    for _ in range(50):
        if socket.is_socket():
            break
        time.sleep(0.1)
    if not socket.is_socket():
        raise SystemExit("No isolated cupsd")
    command("lpadmin", "-p", "ScoopFixture", "-E", "-v", "scoopfixture:/capture",
            "-P", "/probe/fixture.ppd")
    command("lpadmin", "-d", "ScoopFixture")
    command("/probe/capture")
    verify()
