import argparse
import hashlib
import html
import json
import os
import re
import shutil
import subprocess
import sys

TOOL_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(TOOL_DIR))

from boxtools import ROOT, bake

DEFAULT_SITE = os.path.normpath(os.path.join(ROOT, "..", "..", "SanderMertens.github.io"))
ENGINE_APP = "apps/boxweb"
ENGINE_NAME = "boxweb"
ENGINE_DIR = "box"
ENGINE_MODE = "release"
SKIP_EXT = (".py", ".pyc")

INCLUDE_RE = re.compile(r"^\s*include\s+([\w./-]+)", re.M)
PATH_RE = re.compile(r"\"(etc/[^\"]+)\"")


def embedded():
    """The folders the Emscripten build of the engine app embeds, from its project.json."""
    app = os.path.join(ROOT, ENGINE_APP)
    with open(os.path.join(app, "project.json")) as f:
        embed = json.load(f)["lang.c"]["${os Emscripten}"]["embed"]
    return tuple(rel(os.path.join(app, path)) + "/" for path in embed)



def fail(msg):
    print("publish: " + msg, file=sys.stderr)
    sys.exit(1)


def git(site, *args):
    result = subprocess.run(["git", "--literal-pathspecs", *args], cwd=site,
        stdout=subprocess.PIPE, text=True)
    if result.returncode:
        fail("git %s failed in %s" % (args[0], site))
    return result.stdout.strip()


def require_clean_site(site):
    if git(site, "status", "--porcelain", "--untracked-files=normal"):
        fail("site has uncommitted changes: %s" % site)


def prepare_site(site):
    if git(site, "rev-parse", "--show-prefix"):
        fail("the site must be the root of its Git repository")
    require_clean_site(site)
    if git(site, "branch", "--show-current") != "master":
        git(site, "switch", "--quiet", "--no-guess", "master")


def commit_site(site, path, existing, engine):
    if git(site, "branch", "--show-current") != "master":
        fail("site branch changed while publishing")
    paths = [path]
    if engine:
        paths.append("games/" + ENGINE_DIR)
    git(site, "add", "-A", "--", *paths)
    if not git(site, "diff", "--cached", "--name-only", "--", *paths):
        print("site    no changes to commit")
        return
    action = "Republish" if existing else "Add"
    name = "the editor" if path == "editor" else os.path.basename(path)
    message = "%s %s" % (action, name)
    if engine:
        message += " and rebuild the engine"
    git(site, "commit", "--quiet", "--only", "-m", message, "--", *paths)
    print("commit  %s %s" % (git(site, "rev-parse", "--short", "HEAD"), message))


def rel(path):
    return os.path.relpath(os.path.abspath(path), ROOT).replace(os.sep, "/")


def resolve_scene(arg):
    path = os.path.abspath(arg)
    if path.endswith(".flecs"):
        scene = path
    else:
        scene = path.rstrip("/") + ".flecs"
    if not os.path.isfile(scene):
        fail("no scene file '%s'" % rel(scene))
    return rel(scene)


def add_scene(files, scene):
    files.add(scene)
    folder = os.path.join(ROOT, scene[:-len(".flecs")])
    if os.path.isdir(folder):
        for dirpath, dirnames, filenames in os.walk(folder):
            dirnames[:] = [d for d in dirnames
                if d != "texture_cache" and not d.startswith((".", "_"))]
            for f in filenames:
                if f.startswith((".", "_")) or f.endswith(SKIP_EXT):
                    continue
                files.add(rel(os.path.join(dirpath, f)))


def cache_matches_script(cache, script):
    marker = os.path.join(cache, "hash")
    if not os.path.isfile(marker):
        return True
    with open(marker, "rb") as fp:
        stored = fp.read().strip()
    if not stored:
        return True
    with open(os.path.join(ROOT, script), "rb") as fp:
        code = fp.read()
    value = 14695981039346656037
    for byte in code + b"\0":
        value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
    return stored == b"%016x" % value


def collect(scene):
    skip = embedded()
    files = set()
    add_scene(files, scene)
    missing = set()
    scanned = set()
    while True:
        pending = [f for f in files if f.endswith(".flecs") and f not in scanned]
        if not pending:
            break
        for f in pending:
            scanned.add(f)
            with open(os.path.join(ROOT, f), encoding="utf-8", errors="replace") as fp:
                text = fp.read()
            base = os.path.dirname(f)
            for name in INCLUDE_RE.findall(text):
                target = os.path.normpath(os.path.join(base, name + ".flecs")).replace(os.sep, "/")
                if target in files:
                    continue
                if os.path.isfile(os.path.join(ROOT, target)):
                    if os.path.dirname(target) == "etc/scenes":
                        add_scene(files, target)
                    else:
                        files.add(target)
                else:
                    missing.add("%s (include in %s)" % (target, f))
            for path in PATH_RE.findall(text):
                if path.startswith(skip) or path in files:
                    continue
                if os.path.isfile(os.path.join(ROOT, path)):
                    files.add(path)
                elif os.path.isdir(os.path.join(ROOT, path)) or "{" in path:
                    continue
                else:
                    missing.add("%s (in %s)" % (path, f))
    for f in [f for f in files if f.endswith(".flecs")]:
        cache = os.path.join(ROOT, os.path.dirname(f), "texture_cache",
            os.path.basename(f)[:-len(".flecs")])
        if os.path.isdir(cache) and cache_matches_script(cache, f):
            for entry in os.scandir(cache):
                if not entry.name.startswith((".", "_")) and entry.is_file():
                    files.add(rel(entry.path))
    files = sorted(files)
    for path in files:
        if ".." in path.split("/") or os.path.isabs(path):
            fail("asset outside the project: %s" % path)
        if any(part.startswith("_") for part in path.split("/")):
            fail("Jekyll excludes '%s' from the site, rename the file or folder" % path)
    return files, sorted(missing)


def scene_title(scene, name):
    with open(os.path.join(ROOT, scene), encoding="utf-8", errors="replace") as fp:
        first = fp.readline().strip()
    m = re.match(r"//\s*([^:]+):\s*(.*)", first)
    if m:
        return m.group(1).strip(), m.group(2).strip()
    return name.replace("_", " ").title(), ""


def build_engine():
    cmd = ["bake3", ENGINE_APP, "--target", "em", "--cfg", ENGINE_MODE, bake.local_env_flag()]
    print("$ " + " ".join(cmd))
    if subprocess.call(cmd, cwd=ROOT) != 0:
        fail("engine build failed")


def engine_artefacts():
    try:
        dirs = bake.local_env_dirs()
    except bake.SettingsError as e:
        fail("cannot locate the bake3 environment: %s" % e)
    out, searched = bake.web_bin(ENGINE_MODE, dirs, ENGINE_NAME + ".wasm")
    if not out or not os.path.isfile(os.path.join(out, ENGINE_NAME + ".js")):
        fail("no engine build in %s, run without --no-build" % ", ".join(searched))
    return os.path.join(out, ENGINE_NAME + ".js"), os.path.join(out, ENGINE_NAME + ".wasm")


def digest(*paths):
    h = hashlib.sha256()
    for p in paths:
        with open(p, "rb") as fp:
            h.update(fp.read())
    return h.hexdigest()[:12]


def template(name):
    with open(os.path.join(TOOL_DIR, name), encoding="utf-8") as fp:
        return fp.read()


def publish_engine(site):
    js, wasm = engine_artefacts()
    version = digest(js, wasm)
    dst = os.path.join(site, "games", ENGINE_DIR)
    os.makedirs(dst, exist_ok=True)
    shutil.copy2(js, os.path.join(dst, ENGINE_NAME + ".js"))
    shutil.copy2(wasm, os.path.join(dst, ENGINE_NAME + ".wasm"))
    loader = template("loader.js")
    loader = loader.replace("{{VERSION}}", version)
    loader = loader.replace("{{ENGINE}}", ENGINE_NAME)
    loader = loader.replace("{{WASM_SIZE}}", str(os.path.getsize(wasm)))
    with open(os.path.join(dst, "loader.js"), "w", encoding="utf-8") as fp:
        fp.write(loader)
    print("engine  games/%s/%s.wasm (%.1f MB, version %s)" % (
        ENGINE_DIR, ENGINE_NAME, os.path.getsize(wasm) / 1e6, version))


def site_path(site, path):
    dst = os.path.normpath(os.path.join(site, path))
    if os.path.commonpath([site, dst]) != site or dst == site:
        fail("'%s' is not a folder in the site" % path)
    if dst == os.path.join(site, "games", ENGINE_DIR):
        fail("'%s' is reserved for the engine" % path)
    return dst


def publish_game(site, path, scene, title, description, files, args):
    dst = site_path(site, path)
    if os.path.isdir(os.path.join(dst, "etc")):
        shutil.rmtree(os.path.join(dst, "etc"))
    os.makedirs(dst, exist_ok=True)
    size = 0
    entries = []
    for f in files:
        target = os.path.join(dst, f)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copy2(os.path.join(ROOT, f), target)
        n = os.path.getsize(target)
        size += n
        entries.append({"path": f, "size": n})
    game = {"scene": scene, "args": args, "files": entries}
    loader = os.path.relpath(os.path.join(site, "games", ENGINE_DIR, "loader.js"), dst)
    page = template("index.html")
    page = page.replace("{{TITLE}}", html.escape(title))
    page = page.replace("{{DESCRIPTION}}", html.escape(description or title))
    page = page.replace("{{LOADER}}", html.escape(loader.replace(os.sep, "/")))
    page = page.replace("{{GAME}}", json.dumps(game, separators=(",", ":")))
    with open(os.path.join(dst, "index.html"), "w", encoding="utf-8") as fp:
        fp.write(page)
    print("game    %s (%d files, %.1f MB)" % (path, len(files), size / 1e6))


def serve(site, port, path):
    print("serving http://localhost:%d/%s/ (ctrl+c to stop)" % (port, path))
    try:
        subprocess.call([sys.executable, "-m", "http.server", str(port)], cwd=site)
    except KeyboardInterrupt:
        pass


def main():
    p = argparse.ArgumentParser(prog="tools/publish",
        description="Publish a box scene and commit it on the site's local master branch")
    p.add_argument("scene", help="scene to publish, e.g. etc/scenes/castle")
    p.add_argument("args", nargs="*", metavar="ARG",
        help="engine arguments the page runs the scene with, after --, e.g. -- --edit")
    p.add_argument("--name", help="folder under games/ (default: scene name)")
    p.add_argument("--path", help="folder in the site, replaces games/NAME, e.g. editor")
    p.add_argument("--title", help="page title (default: from the first comment of the scene)")
    p.add_argument("--site", default=DEFAULT_SITE, help="site repository (default: %(default)s)")
    p.add_argument("--no-build", action="store_true", help="reuse the last engine build")
    p.add_argument("--no-engine", action="store_true", help="only update the game files")
    p.add_argument("--serve", type=int, nargs="?", const=8000, metavar="PORT",
        help="serve the site locally after publishing")
    args = p.parse_args()

    site = os.path.abspath(args.site)
    if not os.path.isdir(os.path.join(site, "games")):
        fail("no games folder in site '%s'" % site)

    scene = resolve_scene(args.scene)
    name = args.name or os.path.basename(scene)[:-len(".flecs")]
    path = (args.path or "games/" + name).strip("/").replace(os.sep, "/")
    title, description = scene_title(scene, name)
    if args.title:
        title = args.title

    files, missing = collect(scene)
    if missing:
        fail("missing files:\n" + "\n".join(missing))

    prepare_site(site)
    dst = site_path(site, path)
    path = os.path.relpath(dst, site).replace(os.sep, "/")
    existing = os.path.isfile(os.path.join(dst, "index.html"))
    if not args.no_engine:
        if not args.no_build:
            build_engine()
            require_clean_site(site)
        publish_engine(site)
    elif not os.path.isfile(os.path.join(site, "games", ENGINE_DIR, "loader.js")):
        fail("the site has no engine yet, run without --no-engine")

    publish_game(site, path, scene, title, description, files, args.args)
    commit_site(site, path, existing, not args.no_engine)
    require_clean_site(site)
    print("url     https://www.flecs.dev/%s/" % path)

    if args.serve:
        serve(site, args.serve, path)


if __name__ == "__main__":
    main()
