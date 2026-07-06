import argparse
import os
import shutil
import subprocess
import sys
import venv
from pathlib import Path


def run(command, env=None, quiet=False):
    if quiet:
        completed = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
        if completed.returncode != 0:
            raise RuntimeError(completed.stdout.strip() or "command failed: " + " ".join(command))
        return completed.stdout
    subprocess.check_call(command, env=env)
    return ""


def venv_python(root):
    if os.name == "nt":
        return root / "Scripts" / "python.exe"
    return root / "bin" / "python"


def ready_marker(env_root):
    return env_root / "r_audio_player_lyricsync_ml.ready"


def default_env_root(tools):
    forced = os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_ENV_DIR", "").strip()
    if forced:
        return Path(forced).expanduser().resolve()
    return tools.parent / "data" / "lyricsync_venv"


def env_roots(tools, env_dir=None):
    if env_dir:
        return [Path(env_dir).expanduser().resolve()]
    return [default_env_root(tools)]


def python_runs(python):
    try:
        completed = subprocess.run([str(python), "-c", "import sys; print(sys.executable)"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    except Exception:
        return False
    return completed.returncode == 0


def have_imports(python):
    code = "import faster_whisper, rapidfuzz; from faster_whisper import WhisperModel; print('ok')"
    try:
        completed = subprocess.run([str(python), "-c", code], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    except Exception:
        return False
    return completed.returncode == 0


def pip_base(python, wheels):
    command = [str(python), "-m", "pip", "install"]
    if wheels.exists():
        command.extend(["--find-links", str(wheels)])
        if any(wheels.glob("*.whl")):
            command.extend(["--prefer-binary"])
    return command


def install_requirements(python, requirements, wheels, quiet):
    env = os.environ.copy()
    env.setdefault("PIP_DISABLE_PIP_VERSION_CHECK", "1")
    env.setdefault("PYTHONUTF8", "1")
    run([str(python), "-m", "ensurepip", "--upgrade"], env=env, quiet=quiet)
    run([str(python), "-m", "pip", "install", "--upgrade", "pip", "setuptools<82", "wheel"], env=env, quiet=quiet)
    full = pip_base(python, wheels) + ["-r", str(requirements)]
    try:
        run(full, env=env, quiet=quiet)
    except Exception:
        required = ["faster-whisper>=1.2.1", "rapidfuzz>=3.14.0"]
        run(pip_base(python, wheels) + required, env=env, quiet=quiet)
    if os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_INSTALL_DEMUCS", "1").strip().lower() in {"1", "true", "yes", "on"}:
        try:
            run(pip_base(python, wheels) + ["torch>=2", "torchaudio>=2", "demucs>=4.0.1"], env=env, quiet=quiet)
        except Exception:
            pass
    if os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_INSTALL_WHISPERX", "0").strip().lower() in {"1", "true", "yes", "on"}:
        try:
            run(pip_base(python, wheels) + ["whisperx"], env=env, quiet=quiet)
        except Exception:
            pass


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tools-dir", default=str(Path(__file__).resolve().parent))
    parser.add_argument("--env-dir", default="")
    parser.add_argument("--if-missing", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args()
    tools = Path(args.tools_dir).resolve()
    requirements = tools / "lyricsync_ml_requirements.txt"
    wheels = tools / "lyricsync_ml_wheels"
    roots = env_roots(tools, args.env_dir)
    for existing_root in roots:
        existing_python = venv_python(existing_root)
        existing_marker = ready_marker(existing_root)
        if existing_python.exists() and existing_marker.exists() and have_imports(existing_python):
            print(str(existing_python))
            return 0
    if args.check:
        return 1
    if not requirements.exists():
        raise FileNotFoundError(str(requirements))
    env_root = roots[0]
    python = venv_python(env_root)
    marker = ready_marker(env_root)
    env_root.parent.mkdir(parents=True, exist_ok=True)
    if python.exists() and not python_runs(python):
        shutil.rmtree(env_root, ignore_errors=True)
    if not python.exists():
        builder = venv.EnvBuilder(with_pip=True, clear=False, symlinks=os.name != "nt")
        builder.create(str(env_root))
    install_requirements(python, requirements, wheels, args.quiet)
    if not have_imports(python):
        raise RuntimeError("lyric sync ml environment was created but required imports still fail")
    marker.write_text("ok\n", encoding="utf-8")
    print(str(python))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
