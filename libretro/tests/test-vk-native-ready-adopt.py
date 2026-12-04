#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Scope native metadata adoption and replay the actual request/bind fixture."""
from pathlib import Path
import subprocess,sys
from shader_feature_scope import native_adoption_scope
root=Path(sys.argv[1]).resolve()
print('Native prepared metadata adoption scope:',native_adoption_scope(root),flush=True)
if '--scope-only' not in sys.argv:
 subprocess.run([sys.executable,str(Path(__file__).with_name('test-vk-native-fragment-worker.py')),*sys.argv[1:]],check=True)
