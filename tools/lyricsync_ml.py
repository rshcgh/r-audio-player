import argparse
import difflib
import hashlib
import importlib.util
import json
import glob
import site
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

try:
    from rapidfuzz import fuzz
except Exception:
    fuzz = None


def activate_cuda_dll_paths():
    if os.name != "nt":
        return
    roots = []
    try:
        roots.extend(site.getsitepackages())
    except Exception:
        pass
    try:
        user_site = site.getusersitepackages()
        if user_site:
            roots.append(user_site)
    except Exception:
        pass
    seen = set()
    for root in roots:
        for pattern in ("nvidia/*/bin", "nvidia/*/lib", "NVIDIA/*/bin", "NVIDIA/*/lib", "torch/lib", "torch/libs"):
            for candidate in glob.glob(str(Path(root) / pattern)):
                if candidate in seen or not Path(candidate).exists():
                    continue
                seen.add(candidate)
                try:
                    os.add_dll_directory(candidate)
                except Exception:
                    pass
                os.environ["PATH"] = candidate + os.pathsep + os.environ.get("PATH", "")


def clean_line(line):
    line = re.sub(r"\[[^\]]*\]", " ", line)
    line = re.sub(r"<[^>]+>", " ", line)
    line = line.replace("—", "-").replace("–", "-")
    return " ".join(line.strip().split())


def split_lyrics(text):
    lines = []
    for raw in text.replace("\r\n", "\n").replace("\r", "\n").split("\n"):
        cleaned = clean_line(raw)
        if cleaned:
            lines.append(cleaned)
    return lines


def normalize_word(word):
    word = word.lower().replace("’", "'").replace("`", "'")
    word = re.sub(r"[^a-z0-9áéíóúàèìòùäëïöüâêîôûæøåñç'’-]+", "", word)
    word = word.strip("'’- ")
    if word.endswith("in'") and len(word) > 4:
        word = word[:-1] + "g"
    word = re.sub(r"([a-záéíóúàèìòùäëïöüâêîôûæøåñç])\1{2,}", r"\1\1", word)
    return word


def words_from_text(line):
    out = []
    for raw in re.findall(r"[\w'’\-]+", line, flags=re.UNICODE):
        word = normalize_word(raw)
        if word:
            out.append(word)
    return out


def tokenize_line(line, line_index):
    return [{"word": word, "line": line_index} for word in words_from_text(line)]


def similarity(a, b):
    if not a or not b:
        return 0.0
    if a == b:
        return 1.0
    if fuzz is not None:
        return fuzz.ratio(a, b) / 100.0
    return difflib.SequenceMatcher(None, a, b).ratio()


def text_similarity(target_words, source_words):
    if not target_words or not source_words:
        return 0.0
    a = " ".join(target_words)
    b = " ".join(source_words)
    if a == b:
        return 1.0
    if fuzz is not None:
        ratio = fuzz.ratio(a, b) / 100.0
        partial = fuzz.partial_ratio(a, b) / 100.0
        token_set = fuzz.token_set_ratio(a, b) / 100.0
        return max(ratio, partial * 0.92, token_set * 0.86)
    return difflib.SequenceMatcher(None, a, b).ratio()


def overlap_score(target_words, source_words):
    if not target_words or not source_words:
        return 0.0
    remaining = list(source_words)
    matched = 0.0
    for target in target_words:
        best_index = -1
        best = 0.0
        for index, source in enumerate(remaining):
            value = similarity(target, source)
            if value > best:
                best = value
                best_index = index
        if best >= 0.82 and best_index >= 0:
            matched += 1.0
            remaining.pop(best_index)
        elif best >= 0.68 and best_index >= 0:
            matched += 0.55
            remaining.pop(best_index)
    return matched / max(1, len(target_words))


def lyrics_prompt(lines):
    words = []
    for line in lines:
        words.extend(words_from_text(line))
        if len(words) >= 260:
            break
    prompt = " ".join(words[:260])
    return prompt[:1200]


def cache_root():
    root = Path(os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_CACHE", Path(__file__).resolve().parent / "lyricsync_cache"))
    root.mkdir(parents=True, exist_ok=True)
    return root


def audio_signature(audio_path):
    audio = Path(audio_path)
    try:
        stat = audio.stat()
        return str(audio.resolve() if audio.exists() else audio), str(stat.st_mtime_ns), str(stat.st_size)
    except Exception:
        return str(audio_path), "0", "0"


def word_cache_file(audio_path, duration_ms, engine, model_name, source_name):
    material = "\n".join([
        "lyricsync-word-v4",
        *audio_signature(audio_path),
        str(duration_ms),
        engine,
        model_name,
        source_name,
        os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_DEVICE", "auto"),
        os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_COMPUTE", ""),
    ])
    return cache_root() / ("words-" + hashlib.sha1(material.encode("utf-8", "replace")).hexdigest() + ".json")


def load_word_cache(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            payload = json.load(handle)
        items = payload.get("items", [])
        if isinstance(items, list) and items:
            return items
    except Exception:
        pass
    return None


def save_word_cache(path, items):
    if not items:
        return
    try:
        tmp = path.with_suffix(".tmp")
        with open(tmp, "w", encoding="utf-8") as handle:
            json.dump({"items": items}, handle, ensure_ascii=False)
        tmp.replace(path)
    except Exception:
        pass


def demucs_vocal_path(audio_path):
    mode = os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_DEMUCS", "on").strip().lower()
    if mode in {"0", "off", "false", "no"}:
        return []
    if importlib.util.find_spec("demucs") is None:
        return []
    model = os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_DEMUCS_MODEL", "htdemucs")
    root = Path(tempfile.mkdtemp(prefix="r_audio_player_demucs_"))
    try:
        command = [sys.executable, "-m", "demucs.separate", "--two-stems=vocals", "-n", model, "-o", str(root)]
        command.extend(["-d", "cpu"])
        command.append(str(audio_path))
        completed = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=int(os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_DEMUCS_TIMEOUT", "1800")))
        if completed.returncode != 0:
            shutil.rmtree(root, ignore_errors=True)
            return []
        vocals = list(root.rglob("vocals.wav"))
        if vocals:
            return [(str(vocals[0]), str(root), "demucs")]
    except Exception:
        shutil.rmtree(root, ignore_errors=True)
    return []


def model_chain():
    raw = os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_MODEL_CHAIN") or os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_MODEL")
    if not raw:
        raw = "small,base"
    items = []
    for item in raw.split(","):
        item = item.strip()
        if item and item not in items:
            items.append(item)
    return items or ["small", "base"]


def cuda_available():
    activate_cuda_dll_paths()
    try:
        import ctranslate2
        count = getattr(ctranslate2, "get_cuda_device_count", lambda: 0)()
        if int(count) > 0:
            return True
    except Exception:
        pass
    try:
        import torch
        return bool(torch.cuda.is_available())
    except Exception:
        return False


def device_chain():
    requested_compute = os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_COMPUTE", "int8").strip() or "int8"
    return [("cpu", requested_compute)]

def clean_word_items(words):
    out = []
    previous_key = None
    for item in sorted(words, key=lambda value: (value.get("start", 0.0), value.get("end", 0.0))):
        word = normalize_word(str(item.get("word", "")))
        start = item.get("start")
        end = item.get("end")
        if not word or start is None or end is None:
            continue
        start = max(0.0, float(start))
        end = max(start + 0.02, float(end))
        key = (word, round(start, 2), round(end, 2))
        if key == previous_key:
            continue
        previous_key = key
        out.append({"word": word, "start": start, "end": end, "prob": max(0.02, min(1.0, float(item.get("prob", 0.72) or 0.72)))})
    return out


def faster_whisper_word_sets(audio_path, model_name, prompt, lines=None, duration_ms=0):
    from faster_whisper import WhisperModel
    devices = device_chain()
    profiles = [
        {"vad_filter": False, "condition_on_previous_text": False, "beam_size": 5, "best_of": 5, "temperature": 0.0},
        {"vad_filter": False, "condition_on_previous_text": False, "beam_size": 5, "best_of": 5, "temperature": 0.25},
        {"vad_filter": False, "condition_on_previous_text": True, "beam_size": 5, "best_of": 5, "temperature": 0.0},
        {"vad_filter": True, "condition_on_previous_text": False, "beam_size": 5, "best_of": 5, "temperature": 0.0, "vad_parameters": {"min_silence_duration_ms": 180, "speech_pad_ms": 240}},
    ]
    outputs = []
    seen = set()
    last_error = None
    stop_quality = float(os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_PASS_STOP_QUALITY", "0.82"))
    stop_matched = float(os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_PASS_STOP_MATCHED", "0.62"))
    cpu_threads = max(2, min(os.cpu_count() or 4, int(os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_CPU_THREADS", str(os.cpu_count() or 4)))))
    num_workers = max(1, min(4, int(os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_WORKERS", "2"))))
    for device, compute_type in devices:
        try:
            model = WhisperModel(model_name, device=device, compute_type=compute_type, cpu_threads=cpu_threads, num_workers=num_workers)
        except Exception as exc:
            last_error = exc
            lowered = str(exc).lower()
            if device == "cpu" or not any(token in lowered for token in ("cublas", "cuda", "cudnn", "cufft", "cudart")):
                break
            continue
        for index, profile in enumerate(profiles):
            try:
                kwargs = dict(profile)
                kwargs.update({
                    "word_timestamps": True,
                    "initial_prompt": prompt or None,
                    "compression_ratio_threshold": 2.8,
                    "log_prob_threshold": -1.35,
                    "no_speech_threshold": 0.82,
                })
                segments, _info = model.transcribe(audio_path, **kwargs)
                words = []
                for segment in segments:
                    for word in segment.words or []:
                        text = normalize_word(word.word)
                        if text and word.start is not None and word.end is not None:
                            words.append({"word": text, "start": float(word.start), "end": float(word.end), "prob": float(getattr(word, "probability", 0.75) or 0.75)})
                words = clean_word_items(words)
                if words:
                    signature = hashlib.sha1(" ".join(item["word"] for item in words[:320]).encode("utf-8", "replace")).hexdigest()
                    if signature not in seen:
                        seen.add(signature)
                        engine_name = "faster-whisper " + device
                        outputs.append({"words": words, "engine": engine_name, "pass": str(index + 1)})
                        if lines:
                            try:
                                chosen = best_alignment(lines, outputs, duration_ms)
                                if chosen["quality"] >= stop_quality and chosen["matched"] >= max(2, int(len(lines) * stop_matched)):
                                    return outputs
                            except Exception:
                                pass
            except Exception as exc:
                last_error = exc
                lowered = str(exc).lower()
                if device != "cpu" and any(token in lowered for token in ("cublas", "cuda", "cudnn", "cufft", "cudart")):
                    break
    if outputs:
        return outputs
    raise RuntimeError(str(last_error) if last_error else "faster-whisper produced no words")


def whisperx_word_sets(audio_path, model_name, prompt):
    import whisperx
    requested_device = os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_DEVICE", "auto").strip().lower() or "auto"
    requested_compute = os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_COMPUTE", "").strip()
    devices = []
    if requested_device in {"auto", "gpu"}:
        if cuda_available():
            devices.append(("cuda", requested_compute or "float16"))
        devices.append(("cpu", "int8"))
    elif requested_device in {"cuda", "cpu"}:
        devices.append((requested_device, requested_compute or ("float16" if requested_device == "cuda" else "int8")))
        if requested_device != "cpu":
            devices.append(("cpu", "int8"))
    else:
        devices.append(("cpu", "int8"))
    batch_default = "24" if devices and devices[0][0] == "cuda" else "8"
    batch_size = int(os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_BATCH", batch_default))
    last_error = None
    for device, compute_type in devices:
        try:
            model = whisperx.load_model(model_name, device, compute_type=compute_type)
            try:
                result = model.transcribe(audio_path, batch_size=batch_size, initial_prompt=prompt or None)
            except TypeError:
                result = model.transcribe(audio_path, batch_size=batch_size)
            try:
                align_model, metadata = whisperx.load_align_model(language_code=result.get("language", "en"), device=device)
                result = whisperx.align(result.get("segments", []), align_model, metadata, audio_path, device, return_char_alignments=False)
            except Exception:
                pass
            words = []
            for segment in result.get("segments", []):
                for word in segment.get("words", []):
                    text = normalize_word(str(word.get("word", "")))
                    start = word.get("start")
                    end = word.get("end")
                    if text and start is not None and end is not None:
                        words.append({"word": text, "start": float(start), "end": float(end), "prob": float(word.get("score", word.get("probability", 0.75)) or 0.75)})
            words = clean_word_items(words)
            if words:
                return [{"words": words, "engine": "whisperx " + device, "pass": "1"}]
            last_error = RuntimeError("whisperx produced no words")
        except Exception as exc:
            last_error = exc
            lowered = str(exc).lower()
            if device == "cpu" or not any(token in lowered for token in ("cublas", "cuda", "cudnn", "cufft", "cudart")):
                break
    raise RuntimeError(str(last_error) if last_error else "whisperx produced no words")



def transcribe_word_sets(audio_path, lines, duration_ms):
    prompt = lyrics_prompt(lines)
    engine = os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_ENGINE", "auto").strip().lower()
    sources = [(audio_path, "", "original")]
    errors = []
    outputs = []
    engine_order = []
    override_order = os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_ENGINE_ORDER", "").strip().lower()
    if override_order:
        for item in override_order.split(","):
            item = item.strip().replace("_", "-")
            if item in {"faster-whisper", "whisperx"} and item not in engine_order:
                engine_order.append(item)
    elif engine == "auto":
        engine_order.extend(["faster-whisper", "whisperx"])
    else:
        if engine in {"whisperx"}:
            engine_order.append("whisperx")
        if engine in {"faster-whisper", "faster_whisper", "whisper"}:
            engine_order.append("faster-whisper")
    stop_quality = float(os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_EARLY_STOP_QUALITY", "0.82"))
    stop_matched = float(os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_EARLY_STOP_MATCHED", "0.62"))
    demucs_min_quality = float(os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_DEMUCS_MIN_QUALITY", "0.52"))
    whisperx_min_quality = float(os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_WHISPERX_MIN_QUALITY", "0.58"))
    models = model_chain()

    def current_best():
        if not outputs:
            return None
        try:
            return best_alignment(lines, outputs, duration_ms)
        except Exception:
            return None

    def good_enough(chosen, quality):
        return chosen is not None and chosen["quality"] >= quality and chosen["matched"] >= max(2, int(len(lines) * stop_matched))

    for source_path, root, source_name in sources:
        for model_name in models:
            for item in engine_order:
                chosen_now = current_best()
                if item == "whisperx" and outputs and good_enough(chosen_now, whisperx_min_quality):
                    continue
                cache_path = word_cache_file(audio_path, duration_ms, item, model_name, source_name) if source_name == "original" else None
                cached_words = load_word_cache(cache_path) if cache_path is not None else None
                if cached_words:
                    outputs.append({"words": cached_words, "engine": item + " cache", "pass": "cached", "source": source_name, "model": model_name})
                    if good_enough(current_best(), stop_quality):
                        if root:
                            shutil.rmtree(root, ignore_errors=True)
                        return outputs
                    continue
                try:
                    if item == "whisperx":
                        if importlib.util.find_spec("whisperx") is None:
                            raise RuntimeError("whisperx is not installed")
                        produced = whisperx_word_sets(source_path, model_name, prompt)
                    elif item == "faster-whisper":
                        if importlib.util.find_spec("faster_whisper") is None:
                            raise RuntimeError("faster-whisper is not installed")
                        produced = faster_whisper_word_sets(source_path, model_name, prompt, lines, duration_ms)
                    else:
                        raise RuntimeError("unsupported ml backend")
                    for output in produced:
                        output["source"] = source_name
                        output["model"] = model_name
                        outputs.append(output)
                    if cache_path is not None and produced:
                        best_words = max((output.get("words", []) for output in produced), key=len, default=[])
                        save_word_cache(cache_path, best_words)
                    if good_enough(current_best(), stop_quality):
                        if root:
                            shutil.rmtree(root, ignore_errors=True)
                        return outputs
                except Exception as exc:
                    errors.append(item + " " + model_name + " " + source_name + ": " + str(exc))
        if root:
            shutil.rmtree(root, ignore_errors=True)
        if source_name == "original":
            chosen_now = current_best()
            if outputs and good_enough(chosen_now, demucs_min_quality):
                return outputs
            sources.extend(demucs_vocal_path(audio_path))
    if outputs:
        return outputs
    raise RuntimeError("; ".join(errors[-6:]) if errors else "no supported ml backend is installed")

def build_targets(lines):
    tokens = []
    line_ranges = []
    line_tokens = []
    for i, line in enumerate(lines):
        start = len(tokens)
        current = tokenize_line(line, i)
        tokens.extend(current)
        line_ranges.append((start, len(tokens)))
        line_tokens.append([item["word"] for item in current])
    return tokens, line_ranges, line_tokens


def align_tokens(targets, words):
    n = len(targets)
    m = len(words)
    if n == 0 or m == 0:
        return {}
    gap_target = -0.62
    gap_source = -0.16
    previous = [j * gap_source for j in range(m + 1)]
    directions = bytearray((n + 1) * (m + 1))
    for i in range(1, n + 1):
        current = [0.0] * (m + 1)
        current[0] = i * gap_target
        directions[i * (m + 1)] = 2
        target_word = targets[i - 1]["word"]
        for j in range(1, m + 1):
            sim = similarity(target_word, words[j - 1]["word"])
            if sim >= 0.90:
                match_value = 2.45 * sim
            elif sim >= 0.74:
                match_value = 1.45 * sim
            elif sim >= 0.62 and len(target_word) <= 4:
                match_value = 0.55 * sim
            else:
                match_value = -0.58
            diagonal = previous[j - 1] + match_value
            up = previous[j] + gap_target
            left = current[j - 1] + gap_source
            if diagonal >= up and diagonal >= left:
                current[j] = diagonal
                directions[i * (m + 1) + j] = 1
            elif up >= left:
                current[j] = up
                directions[i * (m + 1) + j] = 2
            else:
                current[j] = left
                directions[i * (m + 1) + j] = 3
        previous = current
    mapping = {}
    i = n
    j = m
    while i > 0 or j > 0:
        direction = directions[i * (m + 1) + j]
        if i > 0 and j > 0 and direction == 1:
            sim = similarity(targets[i - 1]["word"], words[j - 1]["word"])
            if sim >= 0.70:
                mapping[i - 1] = j - 1
            i -= 1
            j -= 1
        elif i > 0 and (direction == 2 or j == 0):
            i -= 1
        elif j > 0:
            j -= 1
        else:
            break
    return mapping


def estimate_line_ms(line):
    words = max(1, len(words_from_text(line)))
    chars = len(line)
    pause = 150 if line.rstrip().endswith((".", "!", "?", ",", ";", ":")) else 0
    if words <= 2 and chars <= 14:
        floor = 210
        base = 150
        per_word = 150
    elif words <= 4 and chars <= 26:
        floor = 300
        base = 210
        per_word = 170
    else:
        floor = 460
        base = 290
        per_word = 220
    return max(floor, min(7200, base + words * per_word + chars * 10 + pause))


def expected_times(lines, duration_ms, words):
    if duration_ms <= 0:
        if words:
            duration_ms = int(max(item["end"] for item in words) * 1000.0) + 1200
        else:
            duration_ms = sum(estimate_line_ms(line) for line in lines)
    weights = [estimate_line_ms(line) for line in lines]
    total = max(1, sum(weights))
    out = []
    consumed = 0
    for line, weight in zip(lines, weights):
        short = len(words_from_text(line)) <= 2 and len(line) <= 14
        bias = 0.16 if short else 0.28
        out.append(int((consumed + weight * bias) * duration_ms / total))
        consumed += weight
    return out


def line_candidates(lines, line_tokens, words, duration_ms):
    candidates = []
    word_values = [item["word"] for item in words]
    expected = expected_times(lines, duration_ms, words)
    for i, tokens in enumerate(line_tokens):
        line_items = []
        token_count = max(1, len(tokens))
        min_len = max(1, token_count - (2 if token_count > 3 else 0))
        max_len = min(max(token_count + 5, token_count * 2 + 1), 28)
        for start_index in range(len(words)):
            best_for_start = None
            for length in range(min_len, max_len + 1):
                end_index = start_index + length
                if end_index > len(words):
                    break
                source_words = word_values[start_index:end_index]
                sim = text_similarity(tokens, source_words)
                overlap = overlap_score(tokens, source_words)
                if token_count <= 2:
                    gate = 0.66 if overlap >= 0.55 else 0.78
                else:
                    gate = 0.50 if overlap >= 0.45 else 0.58
                if sim < gate and overlap < 0.62:
                    continue
                selected = words[start_index:end_index]
                avg_prob = sum(item.get("prob", 0.72) for item in selected) / max(1, len(selected))
                start_ms = int(max(0.0, selected[0]["start"] * 1000.0 - (75 if token_count <= 3 else 115)))
                end_ms = int(max(selected[-1]["end"] * 1000.0 + 150.0, start_ms + estimate_line_ms(lines[i]) * 0.58))
                distance = abs(start_ms - expected[i]) / max(900.0, duration_ms * 0.16 if duration_ms > 0 else 1500.0)
                score = sim * 2.45 + overlap * 1.15 + avg_prob * 0.42 - distance * 0.36 - abs(length - token_count) * 0.035
                candidate = {"start_ms": start_ms, "end_ms": end_ms, "text": lines[i], "confidence": max(0.22, min(0.98, sim * 0.58 + overlap * 0.28 + avg_prob * 0.14)), "score": score, "word_start": start_index, "word_end": end_index}
                if best_for_start is None or candidate["score"] > best_for_start["score"]:
                    best_for_start = candidate
            if best_for_start is not None:
                line_items.append(best_for_start)
        if line_items:
            line_items.sort(key=lambda item: item["score"], reverse=True)
            compact = []
            for item in line_items:
                if all(abs(item["start_ms"] - other["start_ms"]) > 180 for other in compact):
                    compact.append(item)
                if len(compact) >= 18:
                    break
            line_items = compact
        candidates.append(line_items)
    return candidates


def mapped_candidates(lines, line_ranges, mapping, words):
    out = [[] for _ in lines]
    for line_index, (start_token, end_token) in enumerate(line_ranges):
        mapped = [mapping[k] for k in range(start_token, end_token) if k in mapping]
        if not mapped:
            continue
        mapped = sorted(mapped)
        selected = [words[index] for index in mapped]
        start = min(item["start"] for item in selected)
        end = max(item["end"] for item in selected)
        matched_count = len(mapped)
        total_count = max(1, end_token - start_token)
        avg_prob = sum(item.get("prob", 0.72) for item in selected) / max(1, len(selected))
        confidence = max(0.26, min(0.98, matched_count / total_count * avg_prob))
        out[line_index].append({"start_ms": int(max(0.0, start * 1000.0 - 100.0)), "end_ms": int(max(start * 1000.0 + 260.0, end * 1000.0 + 160.0)), "text": lines[line_index], "confidence": confidence, "score": 1.15 + confidence * 2.0, "word_start": mapped[0], "word_end": mapped[-1] + 1})
    return out


def choose_sequence(lines, candidates, duration_ms, words):
    n = len(lines)
    if n == 0:
        return [], 0.0, 0
    expected = expected_times(lines, duration_ms, words)
    states = []
    for i, line in enumerate(lines):
        current = []
        current.append({"missing": True, "start_ms": expected[i], "end_ms": expected[i] + estimate_line_ms(line), "score": -0.72, "confidence": 0.0, "text": line})
        for item in candidates[i]:
            item = dict(item)
            item["missing"] = False
            current.append(item)
        states.append(current)
    prev_scores = [state["score"] for state in states[0]]
    back = [[-1] * len(states[0])]
    for i in range(1, n):
        current_scores = [-1e18] * len(states[i])
        current_back = [-1] * len(states[i])
        for j, state in enumerate(states[i]):
            for k, prev in enumerate(states[i - 1]):
                previous_score = prev_scores[k]
                if previous_score <= -1e17:
                    continue
                gap = state["start_ms"] - prev["start_ms"]
                short = len(words_from_text(lines[i])) <= 2 and len(lines[i]) <= 14
                min_gap = 120 if short else 190
                if gap < min_gap:
                    penalty = 3.5 + (min_gap - gap) / 150.0
                else:
                    penalty = min(0.70, max(0, gap - estimate_line_ms(lines[i - 1]) * 2) / 2600.0)
                if not state.get("missing") and not prev.get("missing") and state.get("word_start", 0) < prev.get("word_end", 0):
                    penalty += 2.2
                distance = abs(state["start_ms"] - expected[i]) / max(850.0, duration_ms * 0.12 if duration_ms > 0 else 1400.0)
                score = previous_score + state["score"] - penalty - distance * 0.16
                if score > current_scores[j]:
                    current_scores[j] = score
                    current_back[j] = k
        prev_scores = current_scores
        back.append(current_back)
    index = max(range(len(prev_scores)), key=lambda item: prev_scores[item])
    path = [None] * n
    for i in range(n - 1, -1, -1):
        path[i] = states[i][index]
        index = back[i][index] if i > 0 else -1
        if index < 0 and i > 0:
            index = 0
    known = [None] * n
    matched = 0
    confidence_sum = 0.0
    for i, item in enumerate(path):
        if item and not item.get("missing"):
            known[i] = {"start_ms": item["start_ms"], "end_ms": item["end_ms"], "text": lines[i], "confidence": item.get("confidence", 0.45)}
            matched += 1
            confidence_sum += known[i]["confidence"]
    quality = 0.0
    if n > 0:
        quality = matched / n * 0.62 + (confidence_sum / max(1, matched)) * 0.38
    return known, quality, matched


def interpolate_missing(lines, known, duration_ms, words):
    result = list(known)
    n = len(lines)
    if n == 0:
        return result
    anchors = [i for i, item in enumerate(result) if item is not None]
    if not anchors:
        total = sum(estimate_line_ms(line) for line in lines)
        duration = duration_ms or total
        scale = max(0.55, min(1.8, duration / max(1, total)))
        cursor = 0
        for i, line in enumerate(lines):
            length = int(estimate_line_ms(line) * scale)
            result[i] = {"start_ms": cursor, "end_ms": cursor + length, "text": line, "confidence": 0.16}
            cursor += max(120, length)
        return result
    first = anchors[0]
    cursor = result[first]["start_ms"]
    for i in range(first - 1, -1, -1):
        length = estimate_line_ms(lines[i])
        end = max(0, cursor - 70)
        start = max(0, end - length)
        result[i] = {"start_ms": start, "end_ms": max(start + 120, end), "text": lines[i], "confidence": 0.22}
        cursor = start
    for a, b in zip(anchors, anchors[1:]):
        gap = b - a
        if gap <= 1:
            continue
        start = result[a]["end_ms"] + 50
        end = result[b]["start_ms"] - 55
        weights = [estimate_line_ms(lines[i]) for i in range(a + 1, b)]
        total = max(1, sum(weights))
        span = max(120 * (gap - 1), end - start)
        cursor = start
        for offset, i in enumerate(range(a + 1, b)):
            length = max(120, int(span * weights[offset] / total))
            result[i] = {"start_ms": cursor, "end_ms": min(end, cursor + length), "text": lines[i], "confidence": 0.24}
            cursor += length
    last = anchors[-1]
    cursor = result[last]["end_ms"] + 60
    for i in range(last + 1, n):
        length = estimate_line_ms(lines[i])
        result[i] = {"start_ms": cursor, "end_ms": cursor + length, "text": lines[i], "confidence": 0.22}
        cursor += max(120, length)
    return result


def repair_timing(result):
    for i in range(len(result)):
        line = result[i]
        line["start_ms"] = int(max(0, line["start_ms"]))
        line["end_ms"] = int(max(line["start_ms"] + 90, line["end_ms"]))
    for i in range(1, len(result)):
        minimum = 115 if len(words_from_text(result[i]["text"])) <= 2 and len(result[i]["text"]) <= 14 else 170
        if result[i]["start_ms"] < result[i - 1]["start_ms"] + minimum:
            result[i]["start_ms"] = result[i - 1]["start_ms"] + minimum
            result[i]["end_ms"] = max(result[i]["end_ms"], result[i]["start_ms"] + 120)
    for i in range(len(result) - 1):
        limit = result[i + 1]["start_ms"] - 28
        floor = 105 if len(words_from_text(result[i]["text"])) <= 2 and len(result[i]["text"]) <= 14 else 165
        if limit <= result[i]["start_ms"] + floor:
            result[i]["end_ms"] = max(result[i]["start_ms"] + 75, limit)
        else:
            result[i]["end_ms"] = min(max(result[i]["end_ms"], result[i]["start_ms"] + floor), limit)
    return result


def align_lines(lines, words, duration_ms):
    targets, line_ranges, line_tokens = build_targets(lines)
    mapping = align_tokens(targets, words)
    candidates = line_candidates(lines, line_tokens, words, duration_ms)
    mapped = mapped_candidates(lines, line_ranges, mapping, words)
    for i in range(len(candidates)):
        candidates[i].extend(mapped[i])
        candidates[i].sort(key=lambda item: item["score"], reverse=True)
        compact = []
        for item in candidates[i]:
            if all(abs(item["start_ms"] - other["start_ms"]) > 130 for other in compact):
                compact.append(item)
            if len(compact) >= 20:
                break
        candidates[i] = compact
    known, quality, matched = choose_sequence(lines, candidates, duration_ms, words)
    result = interpolate_missing(lines, known, duration_ms, words)
    result = repair_timing(result)
    return result, quality, matched


def best_alignment(lines, word_sets, duration_ms):
    best = None
    failures = []
    for item in word_sets:
        words = item["words"]
        try:
            synced, quality, matched = align_lines(lines, words, duration_ms)
            score = quality + min(0.22, math.log1p(len(words)) / 28.0) + (0.05 if item.get("source") == "demucs" else 0.0)
            if best is None or score > best["score"]:
                best = {"lines": synced, "quality": quality, "matched": matched, "score": score, "engine": item.get("engine", "ml"), "source": item.get("source", "original"), "model": item.get("model", ""), "pass": item.get("pass", "")}
        except Exception as exc:
            failures.append(str(exc))
    if best is None:
        raise RuntimeError("ml backend produced no usable alignment" + ((": " + "; ".join(failures[-3:])) if failures else ""))
    required = 0.34 if len(lines) >= 6 else 0.24
    if best["quality"] < required or (len(lines) >= 6 and best["matched"] < max(2, int(len(lines) * 0.16))):
        raise RuntimeError("ml backend produced low-confidence alignment")
    return best


def cache_file(audio_path, lyric_text, duration_ms):
    resolved, stamp, size = audio_signature(audio_path)
    material = "\n".join([
        "lyricsync-ml-v12",
        resolved,
        stamp,
        size,
        str(duration_ms),
        os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_MODEL_CHAIN") or os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_MODEL", "small,base"),
        os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_ENGINE", "auto"),
        os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_DEMUCS", "on"),
        os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_DEMUCS_MODEL", "htdemucs"),
        os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_DEVICE", "auto"),
        os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_COMPUTE", ""),
        hashlib.sha1(lyric_text.encode("utf-8", "replace")).hexdigest(),
    ])
    return cache_root() / (hashlib.sha1(material.encode("utf-8", "replace")).hexdigest() + ".json")


def load_cache(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            payload = json.load(handle)
        if payload.get("ok") and payload.get("lines"):
            payload["status"] = str(payload.get("status", "matched with ml backend")) + "; cached"
            return payload
    except Exception:
        return None
    return None


def save_cache(path, payload):
    if not payload.get("ok") or not payload.get("lines"):
        return
    try:
        tmp = path.with_suffix(".tmp")
        with open(tmp, "w", encoding="utf-8") as handle:
            json.dump(payload, handle, ensure_ascii=False)
        tmp.replace(path)
    except Exception:
        pass


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--audio", required=True)
    parser.add_argument("--lyrics", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--duration-ms", type=int, default=0)
    parser.add_argument("--timeout-seconds", type=int, default=0)
    args = parser.parse_args()
    if args.timeout_seconds > 0:
        def watchdog():
            os._exit(124)
        timer = threading.Timer(args.timeout_seconds, watchdog)
        timer.daemon = True
        timer.start()
    os.environ["R_AUDIO_PLAYER_LYRICSYNC_DEVICE"] = "cpu"
    os.environ["R_AUDIO_PLAYER_LYRICSYNC_COMPUTE"] = os.environ.get("R_AUDIO_PLAYER_LYRICSYNC_COMPUTE", "int8") or "int8"
    with open(args.lyrics, "r", encoding="utf-8") as handle:
        lyric_text = handle.read()
    lines = split_lyrics(lyric_text)
    if not lines:
        payload = {"ok": False, "status": "lyrics tag has no usable lyric lines", "lines": []}
    else:
        cache = cache_file(args.audio, lyric_text, args.duration_ms)
        cached = load_cache(cache)
        if cached is not None:
            payload = cached
        else:
            try:
                sets = transcribe_word_sets(args.audio, lines, args.duration_ms)
                chosen = best_alignment(lines, sets, args.duration_ms)
                source = " + demucs" if chosen["source"] == "demucs" else ""
                model = (" " + chosen["model"]) if chosen["model"] else ""
                payload = {"ok": True, "status": "matched with " + chosen["engine"] + model + source + " hybrid", "lines": chosen["lines"]}
                save_cache(cache, payload)
            except Exception as exc:
                payload = {"ok": False, "status": "ml backend failed: " + str(exc), "lines": []}
    with open(args.out, "w", encoding="utf-8") as handle:
        json.dump(payload, handle, ensure_ascii=False)


if __name__ == "__main__":
    main()
