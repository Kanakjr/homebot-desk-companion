"""Turn an agent's final message into one short line for a small screen (stdlib only).

The board shows what a session *did*. The text goes over the LAN, so anything that looks like a
secret, an address or a full path is taken out first, and only a sentence or two is ever kept.
"""
import re

RESULT_MAX = 150

_MAP = {"\u2018": "'", "\u2019": "'", "\u201c": '"', "\u201d": '"', "\u2013": "-", "\u2014": "-",
        "\u2026": "...", "\u2192": "->", "\u00d7": "x", "\u00a0": " ", "\u2022": "-", "\u2212": "-"}

_REDACT = [
    (re.compile(r"-----BEGIN [A-Z ]*KEY-----.*?(?:-----END [A-Z ]*KEY-----|$)", re.S), "[hidden]"),
    (re.compile(r"\b(?:sk|pk|rk|ghp|gho|ghu|ghs|github_pat|glpat|xox[abprs]|hf|AKIA|AIza)[-_A-Za-z0-9]{12,}"), "[hidden]"),
    (re.compile(r"(?i)\b(bearer)\s+[A-Za-z0-9._~+/=-]{8,}"), r"\1 [hidden]"),
    (re.compile(r"(?i)\b((?:[a-z0-9]+[_-])*(?:password|passwd|secret|token|api[_-]?key))(\s*(?:[:=]|\bis\b)\s*)\S+"), r"\1\2[hidden]"),
    (re.compile(r"\b[\w.+-]+@[\w-]+\.[\w.]+\b"), "[email]"),
    (re.compile(r"https?://\S+"), "[link]"),
    (re.compile(r"\b\d{1,3}(?:\.\d{1,3}){3}(?::\d+)?\b"), "[address]"),
    # /Users/x/a/b.py and ~/a/b.py -> b.py
    (re.compile(r"(?<![\w/])(?:~|/(?:Users|home|private|tmp|var|opt|Volumes))(?:/[^\s/,;:)]+)*/([^\s/,;:)]+)"), r"\1"),
    # long random-looking runs: 24+ characters mixing letters and digits
    (re.compile(r"\b(?=[A-Za-z0-9+/=]*\d)(?=[A-Za-z0-9+/=]*[A-Za-z])[A-Za-z0-9+/=]{24,}"), "[hidden]"),
]


def redact(text):
    for rx, rep in _REDACT:
        text = rx.sub(rep, text)
    return text


def plain(text):
    """Markdown -> plain ASCII words (the board's font only has ASCII)."""
    text = re.sub(r"```.*?(?:```|$)", " ", text, flags=re.S)
    text = re.sub(r"!?\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = re.sub(r"[`*]+|(?<!\w)_+|_+(?!\w)", "", text)
    for a, b in _MAP.items():
        text = text.replace(a, b)
    return text.encode("ascii", "ignore").decode()


def summarize(text, limit=RESULT_MAX):
    """The opening sentence(s) of a final message, at most `limit` characters. "" when there is nothing."""
    if not isinstance(text, str) or not text.strip():
        return ""
    text = redact(plain(text[:4000]))
    para = ""
    for block in re.split(r"\n\s*\n", text):
        lines = [ln.strip() for ln in block.splitlines()]
        lines = [re.sub(r"^(?:[-+>]|\d+[.)])\s+", "", ln) for ln in lines
                 if ln and not ln.startswith(("#", "|")) and not re.fullmatch(r"[-=_\s]+", ln)]
        para = re.sub(r"\s+", " ", " ".join(lines)).strip()
        if para:
            break
    if len(para) <= limit:
        return para
    out = ""
    for s in re.split(r"(?<=[.!?])\s+", para):
        if len(out) + len(s) + 1 > limit:
            break
        out = (out + " " + s).strip()
    if out:
        return out
    return para[:limit - 3].rsplit(" ", 1)[0].rstrip(" ,;:-") + "..."
