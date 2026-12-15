"""Where bake3 puts what it builds for this repository: its local environments, the binary of an
app and the folder of a browser build. bake3 has no command that prints these paths, so every
tool derives them here and nowhere else."""
import glob
import json
import os
import re

from boxtools import ROOT

DEFAULT_MODE = "debug"
WEB_PLATFORM = "wasm32-Emscripten"


class SettingsError(Exception):
    """A bake.json that bake3 would refuse; the message names the file."""


def home(environ=None, cwd=ROOT):
    """The global bake3 environment as bake3 resolves it when run from cwd."""
    environ = os.environ if environ is None else environ
    if environ.get("BAKE_LOCAL_ENV") == "1":
        value = environ.get("BAKE_GLOBAL_HOME")
    else:
        value = environ.get("BAKE_HOME")
    if not value:
        return os.path.join(environ.get("HOME") or os.path.expanduser("~"), "bake3")
    if os.path.isabs(value):
        return value
    # Like bake3: relative to cwd, unless an ancestor of cwd has it (the outermost one wins).
    resolved = os.path.join(cwd, value)
    probe = cwd
    while True:
        if os.path.exists(os.path.join(probe, value)):
            resolved = os.path.join(probe, value)
        parent = os.path.dirname(probe)
        if parent == probe:
            return resolved
        probe = parent


def expand_output_dir(value, base_dir, project_id, path, environ=None):
    """Expands an output_dir setting of the bake.json at path for the project project_id."""
    environ = os.environ if environ is None else environ
    if value == "~" or value.startswith("~/"):
        user_home = environ.get("HOME")
        if not user_home:
            raise SettingsError("%s: cannot expand '~' in output_dir '%s': HOME is not set"
                                % (path, value))
        value = os.path.join(user_home, value[2:]) if value[1:] else user_home
    out = []
    used_id = False
    rest = value
    while "${" in rest:
        start = rest.index("${")
        end = rest.find("}", start + 2)
        if end < 0:
            raise SettingsError("%s: unterminated expression in output_dir '%s'"
                                % (path, value))
        parts = rest[start + 2:end].split(None, 1)
        kind = parts[0] if parts else ""
        arg = parts[1].strip() if len(parts) > 1 else None
        if kind == "id" and arg is None:
            sub = project_id
        elif kind == "id" and arg == "underscore":
            sub = re.sub(r"[./]", "_", project_id)
        elif kind == "env" and arg:
            sub = environ.get(arg)
            if not sub:
                raise SettingsError("%s: environment variable '%s' in output_dir '%s' is "
                                    "not set" % (path, arg, value))
        else:
            raise SettingsError("%s: unsupported expression '%s' in output_dir '%s' "
                                "(supported: ${id}, ${id underscore}, ${env <name>})"
                                % (path, rest[start:end + 1], value))
        used_id = used_id or kind == "id"
        out += [rest[:start], sub]
        rest = rest[end + 1:]
    expanded = "".join(out) + rest
    if not used_id:
        raise SettingsError("%s: output_dir '%s' must contain ${id} or ${id underscore}"
                            % (path, value))
    if not expanded:
        raise SettingsError("%s: output_dir '%s' expands to an empty path" % (path, value))
    return os.path.normpath(os.path.join(base_dir, expanded))


def output_dir(project_id, environ=None, cwd=ROOT):
    """The output_dir bake.json sets for project_id, None when it sets none."""
    folder = home(environ, cwd)
    path = os.path.join(folder, "bake.json")
    if not os.path.exists(path):
        return None
    try:
        with open(path) as f:
            text = f.read()
        # bake3 parses bake.json with comments.
        text = re.sub(r'("(?:\\.|[^"\\])*")|/\*.*?\*/|//[^\n]*',
                      lambda m: m.group(1) or "", text, flags=re.S)
        settings = json.loads(text)
    except (OSError, ValueError) as e:
        raise SettingsError("%s: cannot parse the bake3 settings: %s" % (path, e))
    if not isinstance(settings, dict):
        raise SettingsError("%s: cannot parse the bake3 settings (expected a JSON object)"
                            % path)
    value = settings.get("output_dir")
    if value is None:
        return None
    if not isinstance(value, str) or not value:
        raise SettingsError("%s: output_dir must be a non-empty string" % path)
    return expand_output_dir(value, folder, project_id, path, environ)


def local_env_flag(env=None):
    """The bake3 option that builds in the local environment env, the default one when None."""
    return "--local-env=" + env if env else "--local-env"


def local_env_dirs(env=None, environ=None):
    """The bake3 local environments an app built with --local-env[=env] from ROOT may be in."""
    root = project_id(".")
    redirected = output_dir(root, environ)
    bases = [redirected or os.path.join(ROOT, ".bake"),
             os.path.join(os.path.expanduser("~"), ".bake", root)]
    return [os.path.join(base, "local_env", *([env] if env else [])) for base in bases]


def project_dir(app):
    """The project folder of an app given as a folder of ROOT or a name under apps/."""
    if os.path.isdir(os.path.join(ROOT, app)):
        return app
    if os.path.isdir(os.path.join(ROOT, "apps", app)):
        return "apps/" + app
    return app


def project_id(project):
    """The id in the project.json of the project folder project of ROOT."""
    with open(os.path.join(ROOT, project, "project.json")) as f:
        return json.load(f)["id"]


def app_binary(app, mode, dirs):
    """The newest native binary of app built in mode in the local environments dirs, and the
    folders searched."""
    name = project_id(project_dir(app)).split(".")[-1]
    searched = [os.path.join(d, "build", name, "*-%s" % (mode or DEFAULT_MODE)) for d in dirs]
    found = []
    for pattern in searched:
        found += glob.glob(os.path.join(pattern, name))
    return (max(found, key=os.path.getmtime) if found else None), searched


def web_bin(mode, dirs, file):
    """The folder of the browser build in mode that holds file in the local environments dirs,
    and the folders searched."""
    searched = [os.path.join(d, WEB_PLATFORM, mode or DEFAULT_MODE, "bin") for d in dirs]
    for folder in searched:
        if os.path.isfile(os.path.join(folder, file)):
            return folder, searched
    return None, searched
