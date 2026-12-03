"""Code the box tools share: PNG files (png), bake3 test reports (report), the retry of an app
the load guard refused (guard) and the paths of what bake3 builds (bake)."""
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ANSI = re.compile(r"\x1b\[[0-9;]*m")
