# PlatformIO pre-script: ESP-IDF reads sdkconfig.defaults only for options that
# sdkconfig.<env> does not have yet, so a changed os/sdkconfig.* would not reach a build
# that already has one. Remove sdkconfig.<env> when it is older than those files (or
# was made for the old Arduino build); ESP-IDF then makes it again from them.
import glob
import os

Import("env")  # noqa: F821
root = env.subst("$PROJECT_DIR")  # noqa: F821
cfg = os.path.join(root, "sdkconfig." + env["PIOENV"])  # noqa: F821
os.environ["ARCLET_PIOENV"] = env["PIOENV"]  # noqa: F821  (CMakeLists.txt adds os/sdkconfig.<env>)
if os.path.exists(cfg):
    sources = glob.glob(os.path.join(root, "os", "sdkconfig.*")) + [os.path.join(root, "CMakeLists.txt")]
    stale = any(os.path.getmtime(s) > os.path.getmtime(cfg) for s in sources)
    config = open(cfg, encoding="utf-8", errors="replace").read()
    profile_expected = os.environ.get("ARCLET_RELEASE") != "1" or env["PIOENV"].startswith("studio-")  # noqa: F821
    stale = stale or "CONFIG_ARDUINO" in config or ("CONFIG_HEAP_TASK_TRACKING=y" in config) != profile_expected
    if stale:
        print("sdkconfig: os/sdkconfig.* changed, making %s again" % os.path.basename(cfg))
        os.remove(cfg)
