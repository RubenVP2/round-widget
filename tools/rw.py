#!/usr/bin/env python3
"""round-widget host CLI entry point."""

import os
import sys

_TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from round_widget.cli import main  # noqa: E402

if __name__ == "__main__":
    sys.exit(main())
