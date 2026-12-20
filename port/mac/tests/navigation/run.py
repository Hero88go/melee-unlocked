"""Run the native sidebar in an invisible window against a local approval service."""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import threading

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from launch_offscreen import LOOPBACK
from launch_online import environment, fake_site, check_profile

with tempfile.TemporaryDirectory() as temp, fake_site.Server(('127.0.0.1', 0), fake_site.Handler) as server:
    fake_site.STATE = fake_site.State(None)
    fake_site.STATE.log = lambda **event: None
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        home = Path(temp)
        _, env = environment(home, server.server_address)
        env.update(CFFIXED_USER_HOME=temp, MELEE_LAUNCHER_TEST_NO_APP='1',
                   NAV_SIZES=os.getenv('NAV_SIZES', '48'), ROSETTA_ADVERTISE_AVX='1')
        subprocess.run(['/usr/bin/sandbox-exec', '-p', LOOPBACK, Path(sys.argv[1]).resolve()],
                       env=env, cwd=temp, timeout=1200, check=True)
        check_profile(home)
    finally:
        server.shutdown()
        thread.join(timeout=5)
