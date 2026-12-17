#!/usr/bin/env python3
"""Export the chat history of the current Claude Code session as readable Markdown.

Used at handoff time (docs/COORDINATION.md, rule 9): the session writes
docs/history/<area>/chat-<date>-<id>.md next to its handoff note.

Contents: every user and assistant message, every tool call (input) and tool result.
Not exported: the raw transcript (it holds internal fields), hidden reasoning blocks,
images (placeholder only). Long tool inputs/results are shortened (--max-tool).
E-mail addresses are always replaced. Refuses to run while the GitHub repository is
public, because a chat contains personal data (override: --allow-public).

  python3 scripts/export_chat.py --area rendering [--title "Voxel: rendering"]
"""
import argparse, datetime, glob, json, os, re, subprocess, sys

EMAIL = re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}")
REPO = "Leisterbecker/Voxel"


def redact(text: str) -> str:
    return EMAIL.sub("<E-Mail entfernt>", text)


def shorten(text: str, limit: int) -> str:
    if limit > 0 and len(text) > limit:
        return text[:limit] + f"\n… [{len(text) - limit} Zeichen gekürzt]"
    return text


def block_text(content) -> str:
    if isinstance(content, str):
        return content
    parts = []
    for b in content or []:
        t = b.get("type")
        if t == "text":
            parts.append(b.get("text", ""))
        elif t == "image":
            parts.append("[Bild]")
        elif t == "tool_reference":
            parts.append(f"[Werkzeug {b.get('tool_name', '')}]")
    return "\n".join(parts)


def fence(text: str) -> str:
    ticks = "```"
    while ticks in text:
        ticks += "`"
    return f"{ticks}\n{text}\n{ticks}"


def repo_is_private() -> bool:
    try:
        out = subprocess.run(["gh", "api", f"repos/{REPO}", "--jq", ".private"],
                             capture_output=True, text=True, timeout=60)
        return out.stdout.strip() == "true"
    except Exception:
        return False


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--area", required=True, help="Bereich/Branch, z. B. rendering")
    ap.add_argument("--title", default="", help="Sitzungstitel für die Überschrift")
    ap.add_argument("--jsonl", help="Transkript; Standard: neuestes unter ~/.claude/projects")
    ap.add_argument("--out", help="Zielordner; Standard: docs/history/<area>")
    ap.add_argument("--max-tool", type=int, default=4000, help="max. Zeichen je Werkzeug-Ein-/Ausgabe (0 = ungekürzt)")
    ap.add_argument("--allow-public", action="store_true", help="auch bei öffentlichem Repo exportieren")
    a = ap.parse_args()

    if not a.allow_public and not repo_is_private():
        print(f"Abbruch: {REPO} ist öffentlich (oder nicht prüfbar). Chatverläufe enthalten persönliche Daten.",
              file=sys.stderr)
        return 2

    path = a.jsonl
    if not path:
        files = glob.glob(os.path.expanduser("~/.claude/projects/*/*.jsonl"))
        if not files:
            print("Kein Transkript gefunden.", file=sys.stderr)
            return 1
        path = max(files, key=os.path.getmtime)

    rows = [json.loads(l) for l in open(path, encoding="utf-8") if l.strip()]
    sid = next((r.get("sessionId") for r in rows if r.get("sessionId")), os.path.basename(path)[:8])
    first = next((r.get("timestamp") for r in rows if r.get("timestamp")), None)
    day = (first or datetime.date.today().isoformat())[:10]

    out_dir = a.out or os.path.join("docs", "history", a.area)
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, f"chat-{day}-{sid[:8]}.md")

    lines = [f"# Chatverlauf {a.title or a.area}", "",
             f"Bereich `{a.area}`, Transkript `{sid}`, exportiert {datetime.datetime.now():%Y-%m-%d %H:%M}.",
             "Werkzeug-Ein-/Ausgaben gekürzt, E-Mail-Adressen entfernt, interne Denkblöcke nicht enthalten.", ""]
    for r in rows:
        msg = r.get("message")
        if r.get("type") not in ("user", "assistant") or not isinstance(msg, dict):
            continue
        ts = (r.get("timestamp") or "")[:19].replace("T", " ")
        content = msg.get("content")
        if r.get("type") == "assistant":
            for b in content if isinstance(content, list) else []:
                if b.get("type") == "text" and b.get("text", "").strip():
                    lines += [f"### Claude · {ts}", "", b["text"], ""]
                elif b.get("type") == "tool_use":
                    inp = json.dumps(b.get("input", {}), ensure_ascii=False, indent=1)
                    lines += [f"**Werkzeug** `{b.get('name')}` · {ts}", "", fence(shorten(inp, a.max_tool)), ""]
        else:
            if isinstance(content, list) and any(b.get("type") == "tool_result" for b in content):
                for b in content:
                    if b.get("type") == "tool_result":
                        res = block_text(b.get("content"))
                        lines += ["<details><summary>Ergebnis</summary>", "", fence(shorten(res, a.max_tool)),
                                  "", "</details>", ""]
            else:
                text = block_text(content)
                if text.strip():
                    who = "Nutzer" if not r.get("isMeta") else "System"
                    lines += [f"### {who} · {ts}", "", text, ""]

    with open(out, "w", encoding="utf-8") as f:
        f.write(redact("\n".join(lines)))
    print(f"{out} ({os.path.getsize(out) // 1024} KB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
