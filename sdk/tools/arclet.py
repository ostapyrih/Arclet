#!/usr/bin/env python3
"""Compatibility entry for scripts using the former SDK command path."""
import os
from pathlib import Path
import sys

if __name__ == "__main__":
    driver = Path(__file__).resolve().parents[2] / "os/tools/maintain.py"
    os.execv(sys.executable, [sys.executable, "-IB", str(driver), *sys.argv[1:]])
