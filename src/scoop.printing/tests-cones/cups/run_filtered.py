"""Run python3 src/scoop.printing/tests-cones/cups/run_filtered.py with Docker.

The Ubuntu image build downloads CUPS, its PDF filters, and Poppler. The test
itself has no network and no host mounts. All queue changes, the Unix socket
and the capture-only backend are confined to a disposable container.
"""

from pathlib import Path
import shutil
import subprocess
import tempfile
import uuid


def main():
    here = Path(__file__).resolve().parent
    tag = f"scoop-cups-test:{uuid.uuid4().hex}"
    with tempfile.TemporaryDirectory() as context:
        for name in ["Dockerfile", "check.py", "fixture.ppd", "capture.c"]:
            shutil.copyfile(here / "filtered" / name, Path(context) / name)
        shutil.copyfile(here.parents[1] / "native/cups/backend.c", Path(context) / "backend.c")
        subprocess.run(["docker", "build", "-q", "-t", tag, context], check=True)
    try:
        subprocess.run(["docker", "run", "--rm", "--network=none", tag], check=True)
    finally:
        subprocess.run(["docker", "image", "rm", "--no-prune", tag], check=True)


if __name__ == "__main__":
    main()
