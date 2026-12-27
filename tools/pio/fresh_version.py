"""PlatformIO pre-script: keep the on-screen version in step with git.

ESP-IDF reads the app version (`git describe --always --tags --dirty`)
only when CMake configures the build, and PlatformIO reconfigures only
when the CMake files or sdkconfig change. So after a tag or a new commit
an incremental build kept the old label. This compares `git describe`
with what the last build used, and when it differs, touches the build's
`config` folder: PlatformIO then sees it newer than CMakeCache.txt and
reconfigures, which picks up the new version.
"""

import os
import subprocess
from pathlib import Path

Import("env")  # noqa: F821  (provided by PlatformIO)


def describe(project_dir):
    try:
        return subprocess.run(
            ["git", "describe", "--always", "--tags", "--dirty"],
            cwd=project_dir, capture_output=True, text=True, check=True,
        ).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return ""  # not a git checkout: leave the build alone


version = describe(env.subst("$PROJECT_DIR"))  # noqa: F821
build_dir = Path(env.subst("$BUILD_DIR"))  # noqa: F821
stamp = build_dir / "fnc_version.txt"
last = stamp.read_text().strip() if stamp.is_file() else None

if version and version != last:
    config_dir = build_dir / "config"
    if config_dir.is_dir():
        os.utime(config_dir)  # newer than CMakeCache.txt -> reconfigure
        print(f"fresh_version: {last or '?'} -> {version}, reconfiguring")
    build_dir.mkdir(parents=True, exist_ok=True)
    stamp.write_text(version + "\n")
