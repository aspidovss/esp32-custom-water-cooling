"""PlatformIO hook for Standard hardware and emulation."""
from pathlib import Path
import runpy

Import("env")
templates = Path(env.subst("$PROJECT_DIR")) / "web"
target = Path(env.subst("$BUILD_DIR")) / "cwc_pages"
runpy.run_path(str(templates / "build_ui.py"))["build"](target, templates)
env.Append(CPPPATH=[str(target)])
