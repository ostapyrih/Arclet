"""Compatibility entry: upload now belongs to Arclet-CLI."""
import os
from pathlib import Path
import sys

if __name__ == "__main__":
    driver = Path(__file__).resolve().parents[2] / "os/tools/maintain.py"
    os.execv(sys.executable, [sys.executable, "-IB", str(driver), "upload", *sys.argv[1:]])
